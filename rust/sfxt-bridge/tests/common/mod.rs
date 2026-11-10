//! What the bridge's end-to-end tests share: the real binary as a child process read line by
//! line, and fake xlives written from I2 with the crate's codec. Every test file uses a part.
#![allow(dead_code)]

use std::io::{BufRead, BufReader};
use std::net::{Ipv4Addr, SocketAddr};
use std::process::{Child, ChildStdin, Command, Stdio};
use std::sync::mpsc as std_mpsc;
use std::time::{Duration, Instant};

use sfxt_bridge::link::{
    DatagramHeader, DatagramKind, DenyReason, Direction, Frame, FrameReader, Hello, Member,
    TcpOpen, TcpSignal, ANY_SEAT, BRIDGE_CONN_BIT,
};
use sfxt_bridge::seat;
use tokio::io::AsyncWriteExt;
use tokio::net::tcp::{OwnedReadHalf, OwnedWriteHalf};
use tokio::net::{TcpStream, UdpSocket};

pub const WAIT: Duration = Duration::from_secs(5);
pub const BIN: &str = env!("CARGO_BIN_EXE_sfxt-bridge");

/// A running `sfxt-bridge`, its stdout read line by line.
pub struct Bridge {
    child: Child,
    stdin: Option<ChildStdin>,
    lines: std_mpsc::Receiver<String>,
    pub seen: Vec<String>,
    /// L, from its `LINK` line.
    pub link: u16,
}

/// Where a test bridge's room codes go unless the test opts into the real service: a loopback
/// port nothing answers on, so test hosts never store records in the production service (a
/// host there prints `CODE-ERROR short_unavailable` and keeps retrying, which is harmless).
pub const NO_SHORT_SERVICE: &str = "http://127.0.0.1:9/s/v1/";

impl Bridge {
    /// Spawns the binary with these words and waits for its `LINK` line. Room codes go to
    /// NO_SHORT_SERVICE (`spawn_with_codes` for the real one).
    pub fn spawn(args: &[String], link_within: Duration) -> Bridge {
        Self::spawn_with_codes(args, link_within, false)
    }

    /// `spawn`; `real_codes` leaves `SFXT_SHORT_SERVICE` to the bridge's default (the real
    /// short code service) instead of NO_SHORT_SERVICE.
    pub fn spawn_with_codes(args: &[String], link_within: Duration, real_codes: bool) -> Bridge {
        let mut command = Command::new(BIN);
        command.args(args).env_remove("SFXT_LINK_PORT");
        if real_codes {
            command.env_remove("SFXT_SHORT_SERVICE");
        } else if !args.iter().any(|a| a == "--local") {
            command.env("SFXT_SHORT_SERVICE", NO_SHORT_SERVICE);
        }
        let mut child = command
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::inherit())
            .spawn()
            .expect("spawn the bridge");
        let stdout = child.stdout.take().unwrap();
        let (tx, lines) = std_mpsc::channel();
        std::thread::spawn(move || {
            for line in BufReader::new(stdout).lines().map_while(Result::ok) {
                if tx.send(line).is_err() {
                    break;
                }
            }
        });
        let mut bridge = Bridge {
            stdin: child.stdin.take(),
            child,
            lines,
            seen: Vec::new(),
            link: 0,
        };
        let line = bridge.wait_line_within(link_within, |l| l.starts_with("LINK "));
        bridge.link = line[5..].parse().unwrap();
        bridge
    }

    /// `sfxt-bridge hub --link 0 <extra>`.
    pub fn hub(extra: &[&str]) -> Bridge {
        let mut args = words("hub --link 0");
        args.extend(extra.iter().map(|s| s.to_string()));
        Self::spawn(&args, WAIT)
    }

    /// The first stdout line (seen before or new) that matches.
    pub fn wait_line(&mut self, matches: impl Fn(&str) -> bool) -> String {
        self.wait_line_within(WAIT, matches)
    }

    pub fn wait_line_within(&mut self, within: Duration, matches: impl Fn(&str) -> bool) -> String {
        if let Some(line) = self.seen.iter().find(|l| matches(l)) {
            return line.clone();
        }
        let deadline = Instant::now() + within;
        loop {
            let left = deadline.saturating_duration_since(Instant::now());
            let line = self
                .lines
                .recv_timeout(left)
                .unwrap_or_else(|_| panic!("no such bridge line; saw {:?}", self.seen));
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

    /// Waits for the process to end by itself.
    pub fn exits_within(&mut self, within: Duration) -> bool {
        let deadline = Instant::now() + within;
        loop {
            if let Some(status) = self.child.try_wait().unwrap() {
                assert!(status.success(), "bridge exit {status}");
                return true;
            }
            if Instant::now() >= deadline {
                return false;
            }
            std::thread::sleep(Duration::from_millis(20));
        }
    }

    /// Ends the process at once, as a crash or a closed window would: no close goes out.
    pub fn kill(&mut self) {
        let _ = self.child.kill();
        let _ = self.child.wait();
    }

    /// Closes stdin (I5: leave) and returns the STATS line; the bridge must exit by itself.
    pub fn leave(&mut self) -> String {
        drop(self.stdin.take());
        let stats = self.wait_line(|l| l.starts_with("STATS "));
        assert!(self.exits_within(WAIT), "the bridge did not exit");
        stats
    }
}

impl Drop for Bridge {
    fn drop(&mut self) {
        let _ = self.child.kill();
        let _ = self.child.wait();
    }
}

pub fn words(s: &str) -> Vec<String> {
    s.split_whitespace().map(str::to_owned).collect()
}

/// `STATS sent <n> dropped <n> delayed_ms_mean <x>` as (sent, dropped, mean).
pub fn parse_stats(line: &str) -> (u64, u64, f64) {
    let w: Vec<&str> = line.split(' ').collect();
    assert_eq!(
        (w.len(), w[0], w[1], w[3], w[5]),
        (7, "STATS", "sent", "dropped", "delayed_ms_mean"),
        "{line}"
    );
    (
        w[2].parse().unwrap(),
        w[4].parse().unwrap(),
        w[6].parse().unwrap(),
    )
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
    assert!(end.is_ok(), "the bridge did not close the link");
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

    /// REGISTER every 100 ms until the bridge echoes it.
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
        let mut buf = vec![0u8; 64 * 1024];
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

/// A port base B whose ports can be bound now: B (TCP and UDP, the bridge's link) and
/// B+9..B+15 (GGPO, I4). Distinct per call in this process, starting from the process id so
/// parallel runs rarely meet. Windows can hold whole ranges without a listener to show for
/// it, so each candidate is tried.
pub fn free_base() -> u16 {
    use std::sync::atomic::{AtomicU16, Ordering};
    static NEXT: AtomicU16 = AtomicU16::new(0);
    let start = (std::process::id() % 100) as u16 * 200;
    loop {
        let k = NEXT.fetch_add(1, Ordering::Relaxed);
        assert!(k < 2000, "no free port block");
        // In u32: start + k * 32 passes u16::MAX long before k reaches its bound.
        let base = 20000 + ((u32::from(start) + u32::from(k) * 32) % 40000) as u16;
        let free = std::net::TcpListener::bind((Ipv4Addr::LOCALHOST, base)).is_ok()
            && [0]
                .into_iter()
                .chain(9..16)
                .all(|o| std::net::UdpSocket::bind((Ipv4Addr::LOCALHOST, base + o)).is_ok());
        if free {
            return base;
        }
    }
}

/// A fake sidecar's GGPO socket on a port.
pub async fn sidecar(port: u16) -> UdpSocket {
    UdpSocket::bind((Ipv4Addr::LOCALHOST, port))
        .await
        .unwrap_or_else(|e| panic!("bind {port}: {e}"))
}

/// Sends until one arrives (ports are bound as members are seated); the source it came from.
pub async fn ggpo_hop(
    from: &UdpSocket,
    to_port: u16,
    at: &UdpSocket,
    payload: &[u8],
) -> SocketAddr {
    ggpo_hop_within(from, to_port, at, payload, Duration::from_secs(5)).await
}

/// `ggpo_hop` with its own deadline (a route through relays is slower).
pub async fn ggpo_hop_within(
    from: &UdpSocket,
    to_port: u16,
    at: &UdpSocket,
    payload: &[u8],
    within: Duration,
) -> SocketAddr {
    // Windows fails a receive into a buffer smaller than the datagram.
    let mut buf = vec![0u8; 64 * 1024];
    let deadline = Instant::now() + within;
    while Instant::now() < deadline {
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

/// A room of bridges on this PC (`--local`): a host and its guests, each with its xlive.
pub struct Room {
    pub host: Bridge,
    pub ticket: String,
    pub guests: Vec<Bridge>,
    /// Each member's B, host first.
    pub bases: Vec<u16>,
    /// Whether its bridges use the real short code service (`host_with_real_codes`).
    real_codes: bool,
}

/// How long an endpoint may take to come up and connect (the public route resolves the host
/// through discovery and may go by a relay).
pub const BRIDGE_UP: Duration = Duration::from_secs(60);

/// Whether the bridges run `--local` (the default) or over real Iroh: `SFXT_TEST_ROUTE` =
/// `public` (relays and hole punching) or `relay` (the bridges also get
/// `SFXT_BRIDGE_RELAY_ONLY=1`, which the test runner sets); `scripts/tests/bridge-star-public.ps1`.
pub fn local_route() -> bool {
    !matches!(
        std::env::var("SFXT_TEST_ROUTE").as_deref(),
        Ok("public" | "relay")
    )
}

fn route_words(mode: &str, base: u16) -> Vec<String> {
    let local = if local_route() { " --local" } else { "" };
    words(&format!("{mode} --base {base}{local}"))
}

impl Room {
    /// A host with these extra words (`--impair`, `--seed`). Its room codes go nowhere
    /// (NO_SHORT_SERVICE).
    pub fn host(extra: &[&str]) -> Room {
        Self::host_codes(extra, false)
    }

    /// `host`, but this room's bridges store and resolve codes in the real short code service
    /// (only `public_star`, whose last guest joins by the host's code).
    pub fn host_with_real_codes(extra: &[&str]) -> Room {
        Self::host_codes(extra, true)
    }

    fn host_codes(extra: &[&str], real_codes: bool) -> Room {
        let base = free_base();
        let mut args = route_words("host", base);
        args.extend(extra.iter().map(|s| s.to_string()));
        let mut host = Bridge::spawn_with_codes(&args, BRIDGE_UP, real_codes);
        let ticket = host.wait_line(|l| l.starts_with("TICKET "))[7..].to_owned();
        assert_eq!(
            ticket.contains("@127.0.0.1:"),
            local_route(),
            "a --local ticket has its address, a public one does not: {ticket}"
        );
        Room {
            host,
            ticket,
            guests: Vec::new(),
            bases: vec![base],
            real_codes,
        }
    }

    /// One more guest bridge, joining by the ticket; its index in `guests`.
    pub fn join(&mut self, extra: &[&str]) -> usize {
        let ticket = self.ticket.clone();
        self.join_by(&ticket, extra)
    }

    /// One more guest bridge, joining by this ticket or short code.
    pub fn join_by(&mut self, target: &str, extra: &[&str]) -> usize {
        let base = free_base();
        let mut args = vec!["join".to_owned(), target.to_owned()];
        args.extend(route_words("", base));
        args.extend(extra.iter().map(|s| s.to_string()));
        self.guests
            .push(Bridge::spawn_with_codes(&args, BRIDGE_UP, self.real_codes));
        self.bases.push(base);
        self.guests.len() - 1
    }

    /// The bridge of member i (0 = the host).
    pub fn bridge(&mut self, i: usize) -> &mut Bridge {
        if i == 0 {
            &mut self.host
        } else {
            &mut self.guests[i - 1]
        }
    }
}

/// An xlive seated through its bridge with an unused XUID.
pub async fn seat_xlive(bridge: &Bridge, xuid: u64, base: u16) -> Xlive {
    Xlive::join(bridge.link, hello(xuid, ANY_SEAT, base)).await
}
