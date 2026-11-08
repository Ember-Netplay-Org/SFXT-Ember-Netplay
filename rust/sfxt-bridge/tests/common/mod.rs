//! The harness for the `sfxt-bridge hub` tests: the real binary, and fake xlives written from
//! I2 with the crate's codec. Every hub listens on a free port (`--link 0`); the GGPO tests
//! probe for free port bases.
use std::io::{BufRead, BufReader};
use std::net::{Ipv4Addr, SocketAddr};
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::mpsc as std_mpsc;
use std::time::{Duration, Instant};

use sfxt_bridge::link::{
    DatagramHeader, DatagramKind, DenyReason, Direction, Frame, FrameReader, Hello, Member,
    TcpOpen, TcpSignal, BRIDGE_CONN_BIT,
};
use sfxt_bridge::seat;
use tokio::io::AsyncWriteExt;
use tokio::net::tcp::{OwnedReadHalf, OwnedWriteHalf};
use tokio::net::{TcpStream, UdpSocket};

pub const WAIT: Duration = Duration::from_secs(5);
pub const BIN: &str = env!("CARGO_BIN_EXE_sfxt-bridge");

pub struct Hub {
    pub child: Child,
    pub stdin: Option<ChildStdin>,
    pub lines: std_mpsc::Receiver<String>,
    pub seen: Vec<String>,
    pub link: u16,
}

impl Hub {
    pub fn start(extra: &[&str]) -> Hub {
        let mut child = Command::new(BIN)
            .args(["hub", "--link", "0"])
            .args(extra)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::inherit())
            .spawn()
            .expect("spawn the hub");
        let stdout = child.stdout.take().unwrap();
        let (tx, lines) = std_mpsc::channel();
        std::thread::spawn(move || {
            for line in BufReader::new(stdout).lines().map_while(Result::ok) {
                if tx.send(line).is_err() {
                    break;
                }
            }
        });
        let mut hub = Hub {
            stdin: child.stdin.take(),
            child,
            lines,
            seen: Vec::new(),
            link: 0,
        };
        let line = hub.wait_line(|l| l.starts_with("LINK "));
        hub.link = line[5..].parse().unwrap();
        hub
    }

    /// The first stdout line (seen before or new) that matches.
    pub fn wait_line(&mut self, matches: impl Fn(&str) -> bool) -> String {
        if let Some(line) = self.seen.iter().find(|l| matches(l)) {
            return line.clone();
        }
        let deadline = Instant::now() + WAIT;
        loop {
            let left = deadline.saturating_duration_since(Instant::now());
            let line = self
                .lines
                .recv_timeout(left)
                .unwrap_or_else(|_| panic!("no such hub line; saw {:?}", self.seen));
            self.seen.push(line.clone());
            if matches(&line) {
                return line;
            }
        }
    }

    pub fn command(&mut self, line: &str) {
        use std::io::Write;
        let stdin = self.stdin.as_mut().unwrap();
        writeln!(stdin, "{line}").unwrap();
        stdin.flush().unwrap();
    }

    /// Closes stdin (I5: leave) and returns the STATS line; the hub must exit by itself.
    pub fn leave(&mut self) -> String {
        drop(self.stdin.take());
        let stats = self.wait_line(|l| l.starts_with("STATS "));
        let deadline = Instant::now() + WAIT;
        loop {
            if let Some(status) = self.child.try_wait().unwrap() {
                assert!(status.success(), "hub exit {status}");
                return stats;
            }
            assert!(Instant::now() < deadline, "the hub did not exit");
            std::thread::sleep(Duration::from_millis(20));
        }
    }
}

impl Drop for Hub {
    fn drop(&mut self) {
        let _ = self.child.kill();
        let _ = self.child.wait();
    }
}

pub fn hello(xuid: u64, seat: u8, base: u16) -> Hello {
    Hello {
        version: 1,
        pid: std::process::id(),
        requested_seat: seat,
        port_base: base,
        xuid,
        name: format!("x{xuid}"),
    }
}

/// A fake xlive: the link's two halves and its datagram socket.
pub struct Xlive {
    pub reader: FrameReader<OwnedReadHalf>,
    pub writer: OwnedWriteHalf,
    pub udp: UdpSocket,
    pub link: u16,
    pub seat: u8,
    pub gen: u8,
    pub nonce: [u8; 8],
}

pub async fn connect(link: u16, hello: Hello) -> (FrameReader<OwnedReadHalf>, OwnedWriteHalf) {
    let stream = TcpStream::connect((Ipv4Addr::LOCALHOST, link))
        .await
        .unwrap();
    stream.set_nodelay(true).unwrap();
    let (read, mut write) = stream.into_split();
    let bytes = Frame::Hello(hello).encode(Direction::ToBridge).unwrap();
    write.write_all(&bytes).await.unwrap();
    (FrameReader::new(read, Direction::ToXlive), write)
}

pub async fn next(reader: &mut FrameReader<OwnedReadHalf>) -> Frame {
    tokio::time::timeout(WAIT, reader.next())
        .await
        .expect("a frame in time")
        .expect("a well-formed frame")
        .expect("the link is open")
}

/// The link ends (EOF or an error) in time.
pub async fn closed(reader: &mut FrameReader<OwnedReadHalf>) {
    let end = tokio::time::timeout(WAIT, async {
        loop {
            match reader.next().await {
                Ok(Some(_)) => continue,
                _ => return,
            }
        }
    })
    .await;
    assert!(end.is_ok(), "the hub did not close the link");
}

/// HELLO and the DENY it gets, then the close.
pub async fn denied(link: u16, hello: Hello) -> DenyReason {
    let (mut reader, _writer) = connect(link, hello).await;
    let Frame::Deny(reason) = next(&mut reader).await else {
        panic!("not a DENY")
    };
    closed(&mut reader).await;
    reason
}

impl Xlive {
    pub async fn join(link: u16, h: Hello) -> Xlive {
        let (mut reader, writer) = connect(link, h).await;
        let Frame::Seat(s) = next(&mut reader).await else {
            panic!("not a SEAT")
        };
        assert_eq!(s.ina, seat::in_addr(s.seat, s.gen));
        assert_eq!(s.xnaddr, seat::xnaddr(s.seat, s.gen, &s.room_nonce));
        Xlive {
            reader,
            writer,
            udp: UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).await.unwrap(),
            link,
            seat: s.seat,
            gen: s.gen,
            nonce: s.room_nonce,
        }
    }

    pub async fn send(&mut self, frame: Frame) {
        let bytes = frame.encode(Direction::ToBridge).unwrap();
        self.writer.write_all(&bytes).await.unwrap();
    }

    pub async fn recv(&mut self) -> Frame {
        next(&mut self.reader).await
    }

    /// The next frame that matches, skipping others (MEMBER noise from joins).
    pub async fn recv_until(&mut self, matches: impl Fn(&Frame) -> bool) -> Frame {
        loop {
            let frame = self.recv().await;
            if matches(&frame) {
                return frame;
            }
        }
    }

    pub async fn member(&mut self, seat: u8, up: bool) -> Member {
        let Frame::Member(m) = self
            .recv_until(|f| matches!(f, Frame::Member(m) if m.seat == seat && m.up == up))
            .await
        else {
            unreachable!()
        };
        m
    }

    /// REGISTER every 100 ms until the hub echoes it.
    pub async fn register(&self) {
        let reg = DatagramHeader {
            kind: DatagramKind::Register,
            seat: self.seat,
            src_port: 0,
            dst_port: 0,
        }
        .encode(&[]);
        let mut buf = [0u8; 64];
        for _ in 0..50 {
            self.udp
                .send_to(&reg, (Ipv4Addr::LOCALHOST, self.link))
                .await
                .unwrap();
            let got =
                tokio::time::timeout(Duration::from_millis(100), self.udp.recv_from(&mut buf));
            if let Ok(Ok((n, _))) = got.await {
                let (h, _) = DatagramHeader::parse(&buf[..n]).unwrap();
                assert_eq!((h.kind, h.seat), (DatagramKind::Register, self.seat));
                return;
            }
        }
        panic!("REGISTER was never echoed");
    }

    pub async fn send_datagram(&self, kind: DatagramKind, dst: u8, port: u16, payload: &[u8]) {
        let bytes = DatagramHeader {
            kind,
            seat: dst,
            src_port: port,
            dst_port: port,
        }
        .encode(payload);
        self.udp
            .send_to(&bytes, (Ipv4Addr::LOCALHOST, self.link))
            .await
            .unwrap();
    }

    pub async fn recv_datagram(&self, within: Duration) -> Option<(DatagramHeader, Vec<u8>)> {
        let mut buf = vec![0u8; 2048];
        let (n, _) = tokio::time::timeout(within, self.udp.recv_from(&mut buf))
            .await
            .ok()?
            .ok()?;
        let (h, payload) = DatagramHeader::parse(&buf[..n]).unwrap();
        Some((h, payload.to_vec()))
    }

    /// TCP_OPEN to a seat; returns the INCOMING's id at the far end after it accepts.
    pub async fn dial(&mut self, peer: &mut Xlive, conn: u32) -> u32 {
        self.send(open(conn, peer.seat)).await;
        let Frame::TcpIncoming(i) = peer
            .recv_until(|f| matches!(f, Frame::TcpIncoming(_)))
            .await
        else {
            unreachable!()
        };
        assert!(i.conn & BRIDGE_CONN_BIT != 0);
        assert_eq!(
            (i.src_seat, i.src_gen, i.src_port, i.dst_port),
            (self.seat, self.gen, 1000, 1000)
        );
        peer.send(Frame::Tcp(TcpSignal::Accepted, i.conn)).await;
        let got = self.recv_until(|f| matches!(f, Frame::Tcp(..))).await;
        assert_eq!(got, Frame::Tcp(TcpSignal::Accepted, conn));
        i.conn
    }
}

pub fn open(conn: u32, dst_seat: u8) -> Frame {
    Frame::TcpOpen(TcpOpen {
        conn,
        src_port: 1000,
        dst_seat,
        dst_port: 1000,
    })
}

/// A port base B for a GGPO test whose B+9..B+15 can be bound now: distinct per call in this
/// process, starting from the process id so parallel runs rarely meet. Windows can hold
/// whole ranges without a listener to show for it, so each candidate is tried.
pub fn free_base() -> u16 {
    use std::sync::atomic::{AtomicU16, Ordering};
    static NEXT: AtomicU16 = AtomicU16::new(0);
    let start = (std::process::id() % 100) as u16 * 200;
    loop {
        let k = NEXT.fetch_add(1, Ordering::Relaxed);
        assert!(k < 2000, "no free GGPO port block");
        let base = 20000 + ((u32::from(start) + u32::from(k) * 32) % 40000) as u16;
        let free =
            (9..16).all(|o| std::net::UdpSocket::bind((Ipv4Addr::LOCALHOST, base + o)).is_ok());
        if free {
            return base;
        }
    }
}

pub async fn sidecar(port: u16) -> UdpSocket {
    UdpSocket::bind((Ipv4Addr::LOCALHOST, port))
        .await
        .unwrap_or_else(|e| panic!("bind {port}: {e}"))
}

/// Sends until one arrives (the hub binds the ports as the member is seated).
pub async fn ggpo_hop(
    from: &UdpSocket,
    to_port: u16,
    at: &UdpSocket,
    payload: &[u8],
) -> SocketAddr {
    let mut buf = [0u8; 2048];
    for _ in 0..50 {
        from.send_to(payload, (Ipv4Addr::LOCALHOST, to_port))
            .await
            .unwrap();
        if let Ok(Ok((n, src))) =
            tokio::time::timeout(Duration::from_millis(100), at.recv_from(&mut buf)).await
        {
            assert_eq!(&buf[..n], payload);
            return src;
        }
    }
    panic!("GGPO to {to_port} never arrived");
}
