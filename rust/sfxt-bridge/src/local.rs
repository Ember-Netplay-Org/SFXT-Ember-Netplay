//! A bridge's own side on this PC (BUILD_PLAN §2 I2, I4): the link server for its one xlive
//! on 127.0.0.1:L (TCP frames and UDP datagrams), and the sidecar's GGPO ports
//! `127.0.0.1:B+10+s`, one per remote seat s, that deliver seat s's GGPO to `B+9`.
//!
//! Also the pieces the hub shares with the bridges: the link writer, the impairment at the
//! origin (`Shaper`) with its ordered release of stream items and its STATS counters. The
//! bridges' stdout line writer is here too; the hub has its own output thread (hub.rs).
//!
//! A bridge serves one xlive. A second link while one is open is told DENY FULL and closed;
//! after the first one ends, the next is served.
use std::collections::HashMap;
use std::hash::Hash;
use std::io;
use std::net::{Ipv4Addr, SocketAddr};
use std::sync::atomic::{AtomicU64, AtomicUsize, Ordering};
use std::sync::{Arc, Mutex, MutexGuard, OnceLock};
use std::time::Duration;

use tokio::io::AsyncWriteExt;
use tokio::net::tcp::OwnedWriteHalf;
use tokio::net::{TcpStream, UdpSocket};
use tokio::sync::mpsc;
use tokio::task::AbortHandle;
use tokio::time::Instant;

use crate::impair::{Arming, Config, DatagramClass, Decision, Impairer, StreamClock};
use crate::link::{
    DatagramHeader, DenyReason, Direction, Frame, FrameReader, LinkError, LinkServer,
};

/// GGPO's own port is B+9; the bridge's port for remote seat s is B+10+s (I4).
pub const GGPO_LOCAL_OFFSET: u16 = 9;
pub const GGPO_REMOTE_OFFSET: u16 = 10;
/// Above the game's 1200-byte datagrams and GGPO's; a larger one is cut by the OS.
pub const DATAGRAM_BUFFER: usize = 64 * 1024;
/// Bytes a link writer gathers into one write.
const WRITE_BATCH: usize = 256 * 1024;

/// One line to whoever reads the bridge (the sidecar, a test), flushed at once.
pub fn emit(line: &str) {
    use std::io::Write;
    let mut out = io::stdout().lock();
    let _ = writeln!(out, "{line}");
    let _ = out.flush();
}

/// Windows wakes timers every 15.6 ms unless a process asks for better; the impairment's
/// delays are milliseconds.
#[cfg(windows)]
pub fn fine_timers() {
    #[link(name = "winmm")]
    extern "system" {
        fn timeBeginPeriod(period: u32) -> u32;
    }
    // SAFETY: timeBeginPeriod takes a plain integer and has no memory effects; the period is
    // released when the process ends.
    unsafe {
        timeBeginPeriod(1);
    }
}

#[cfg(not(windows))]
pub fn fine_timers() {}

/// A process started by one that ignores Ctrl+C (SetConsoleCtrlHandler(NULL, TRUE)) inherits that,
/// and then never sees the Ctrl+C the harness sends to make it print STATS and leave. Clearing the
/// flag first makes `tokio::signal::ctrl_c` work however the bridge was started.
#[cfg(windows)]
pub fn accept_ctrl_c() {
    #[link(name = "kernel32")]
    extern "system" {
        fn SetConsoleCtrlHandler(handler: *const std::ffi::c_void, add: i32) -> i32;
    }
    // SAFETY: a null handler with add = 0 only clears this process's "ignore Ctrl+C" flag.
    unsafe {
        SetConsoleCtrlHandler(std::ptr::null(), 0);
    }
}

#[cfg(not(windows))]
pub fn accept_ctrl_c() {}

pub fn bind_udp(port: u16) -> io::Result<UdpSocket> {
    let socket = std::net::UdpSocket::bind((Ipv4Addr::LOCALHOST, port))?;
    socket.set_nonblocking(true)?;
    UdpSocket::from_std(socket)
}

/// A receive error on a UDP socket. On Windows a send to a closed port makes the next receive
/// fail with WSAECONNRESET; that and its kin pass, anything else waits a moment first.
pub async fn transient(e: io::Error) {
    if !matches!(
        e.kind(),
        io::ErrorKind::ConnectionReset | io::ErrorKind::ConnectionRefused
    ) {
        tokio::time::sleep(Duration::from_millis(10)).await;
    }
}

pub enum Write {
    Bytes(Vec<u8>),
    /// Shut the link down once everything before this is out.
    Close,
}

/// Writes what a link is sent, batched, until it is closed or broken.
pub async fn write_loop<W: tokio::io::AsyncWrite + Unpin>(
    mut writer: W,
    mut rx: mpsc::UnboundedReceiver<Write>,
) {
    let mut buf = Vec::new();
    while let Some(first) = rx.recv().await {
        let mut close = false;
        let mut next = Some(first);
        while let Some(msg) = next.take() {
            match msg {
                Write::Bytes(bytes) => buf.extend_from_slice(&bytes),
                Write::Close => {
                    close = true;
                    break;
                }
            }
            if buf.len() < WRITE_BATCH {
                next = rx.try_recv().ok();
            }
        }
        if !buf.is_empty() && writer.write_all(&buf).await.is_err() {
            return;
        }
        buf.clear();
        if close {
            let _ = writer.shutdown().await;
            return;
        }
    }
}

/// Items from one origin to one receiver released in order at their due times (I7 streams:
/// `max(prev_due, now + delay + jitter)`).
pub struct Ordered<T> {
    tx: mpsc::UnboundedSender<(Instant, T)>,
    /// Items queued and not yet delivered; while any are, new ones queue too.
    in_flight: Arc<AtomicUsize>,
    /// Shared with the queue task.
    deliver: Arc<dyn Fn(T) + Send + Sync>,
    pub clock: StreamClock,
}

impl<T: Send + 'static> Ordered<T> {
    pub fn new(deliver: impl Fn(T) + Send + Sync + 'static) -> Self {
        let deliver: Arc<dyn Fn(T) + Send + Sync> = Arc::new(deliver);
        let (tx, mut rx) = mpsc::unbounded_channel::<(Instant, T)>();
        let in_flight = Arc::new(AtomicUsize::new(0));
        let (count, queued) = (in_flight.clone(), deliver.clone());
        tokio::spawn(async move {
            while let Some((due, item)) = rx.recv().await {
                tokio::time::sleep_until(due).await;
                queued(item);
                count.fetch_sub(1, Ordering::SeqCst);
            }
        });
        Self {
            tx,
            in_flight,
            deliver,
            clock: StreamClock::default(),
        }
    }

    /// Delivers the item now (on the caller's thread) when it is due and nothing is queued
    /// before it, else queues it.
    pub fn push(&self, due: Instant, now: Instant, item: T) {
        if due <= now && self.in_flight.load(Ordering::SeqCst) == 0 {
            return (self.deliver)(item);
        }
        self.in_flight.fetch_add(1, Ordering::SeqCst);
        let _ = self.tx.send((due, item));
    }
}

/// The impairment at one origin (the hub, a bridge) and its STATS. `log` is the caller's
/// stderr line writer, so its lines keep the mode's prefix.
pub struct Shaper {
    impair: Impairer,
    pub stats: Stats,
    seed: u64,
    start: Instant,
    log: fn(&str),
}

impl Shaper {
    pub fn new(config: Config, seed: u64, log: fn(&str)) -> Self {
        if !config.rules.is_empty() {
            log(&format!("impair {config} seed {seed}"));
        }
        Self {
            impair: Impairer::new(config, seed, Arming::FirstGgpo),
            stats: Stats::default(),
            seed,
            start: Instant::now(),
            log,
        }
    }

    fn set(&mut self, config: Config) {
        (self.log)(&format!("impair {config} seed {}", self.seed));
        self.impair = Impairer::new(config, self.seed, Arming::FirstGgpo);
    }

    fn now_ms(&self) -> u64 {
        self.start.elapsed().as_millis() as u64
    }

    fn at(&self, ms: u64) -> Instant {
        self.start + Duration::from_millis(ms)
    }

    /// One datagram this origin sends: when it is due (at or before `Instant::now()`: send it
    /// at once), or None: dropped.
    pub fn datagram(&mut self, src: u8, dst: u8, class: DatagramClass) -> Option<Instant> {
        let now_ms = self.now_ms();
        let decision = self.impair.datagram(src, dst, class, now_ms);
        let armed = self.impair.armed(src, dst);
        self.stats.count(armed, decision, now_ms);
        (!decision.drop).then(|| self.at(decision.due_ms))
    }

    /// One round-trip probe this origin sends (`Impairer::probe`): when it is due, or None:
    /// dropped. Not in STATS, which counts the traffic the model shapes for the game.
    pub fn probe(&mut self, src: u8, dst: u8) -> Option<Instant> {
        let decision = self.impair.probe(src, dst, self.now_ms());
        (!decision.drop).then(|| self.at(decision.due_ms))
    }

    /// One stream item this origin sends from src to dst, in order behind the earlier ones on
    /// the queue at `key` (made with `make_deliver`'s delivery the first time).
    pub fn stream_item<K, T, D>(
        &mut self,
        queues: &mut HashMap<K, Ordered<T>>,
        key: K,
        (src, dst): (u8, u8),
        item: T,
        make_deliver: impl FnOnce() -> D,
    ) where
        K: Hash + Eq,
        T: Send + 'static,
        D: Fn(T) + Send + Sync + 'static,
    {
        let queue = queues
            .entry(key)
            .or_insert_with(|| Ordered::new(make_deliver()));
        let now_ms = self.now_ms();
        let due_ms = self.impair.stream_chunk(src, dst, now_ms, &mut queue.clock);
        queue.push(self.at(due_ms), self.at(now_ms), item);
    }
}

/// `!impair <cfg>` (I5): the origin's new config; the model's counters start again. Any other
/// line is not this command.
pub fn impair_command(shaper: &mut Shaper, line: &str) {
    let Some(cfg) = line.strip_prefix("!impair") else {
        return;
    };
    match Config::parse(cfg) {
        Ok(config) => shaper.set(config),
        Err(e) => (shaper.log)(&format!("!impair{cfg}: {e}")),
    }
}

/// The STATS counters (I5) of one origin: sent counts the datagrams offered on armed links
/// (the ones loss can apply to), dropped those dropped, and the mean is the delay drawn for
/// every delivered datagram.
#[derive(Default)]
pub struct Stats {
    pub sent: u64,
    pub dropped: u64,
    pub delivered: u64,
    pub delay_sum_ms: u64,
}

impl Stats {
    /// One impairment decision, made at now_ms on a link that is (or is not) armed.
    pub fn count(&mut self, armed: bool, decision: Decision, now_ms: u64) {
        if armed {
            self.sent += 1;
            self.dropped += u64::from(decision.drop);
        }
        if !decision.drop {
            self.delivered += 1;
            self.delay_sum_ms += decision.due_ms - now_ms;
        }
    }

    pub fn line(&self) -> String {
        let mean = if self.delivered == 0 {
            0.0
        } else {
            self.delay_sum_ms as f64 / self.delivered as f64
        };
        format!(
            "STATS sent {} dropped {} delayed_ms_mean {mean:.1}",
            self.sent, self.dropped
        )
    }
}

/// A link to this bridge's xlive, numbered from 1 in connect order.
pub type LinkId = u64;

/// What the local side hears, called from its tasks with none of its locks held. The
/// receivers are Arcs so a handler can hand itself to the tasks it starts.
pub trait LocalSink: Send + Sync + 'static {
    /// A link was accepted (HELLO not read yet).
    fn linked(self: Arc<Self>, link: LinkId);
    fn frame(self: Arc<Self>, link: LinkId, frame: Frame);
    /// The link ended: closed, broken, malformed, or closed by `Local::close`.
    fn unlinked(self: Arc<Self>, link: LinkId);
    /// A datagram on the link's UDP port, header parsed (REGISTER included).
    fn datagram(self: Arc<Self>, from: SocketAddr, header: DatagramHeader, payload: &[u8]);
    /// The sidecar sent this to its port for remote seat `to`.
    fn ggpo(self: Arc<Self>, to: u8, payload: &[u8]);
}

/// A GGPO port this side bound and the task reading it.
pub struct GgpoPort {
    pub socket: Arc<UdpSocket>,
    pub task: AbortHandle,
}

#[derive(Default)]
struct Inner {
    /// The link being served and its writer.
    link: Option<(LinkId, mpsc::UnboundedSender<Write>)>,
    /// The xlive's datagram socket, from its REGISTER.
    xlive_udp: Option<SocketAddr>,
    ggpo: HashMap<u8, GgpoPort>,
}

pub struct Local {
    pub port: u16,
    /// B (I4).
    pub base: u16,
    udp: Arc<UdpSocket>,
    inner: Mutex<Inner>,
    sink: OnceLock<Arc<dyn LocalSink>>,
    next_link: AtomicU64,
}

impl Local {
    /// Binds the link on L (0 picks a free port; `port` says which).
    pub async fn bind(link: u16, base: u16) -> io::Result<(Arc<Self>, tokio::net::TcpListener)> {
        let server = LinkServer::bind(link).await?;
        let local = Arc::new(Self {
            port: server.port,
            base,
            udp: Arc::new(server.udp),
            inner: Mutex::new(Inner::default()),
            sink: OnceLock::new(),
            next_link: AtomicU64::new(1),
        });
        Ok((local, server.tcp))
    }

    fn lock(&self) -> MutexGuard<'_, Inner> {
        self.inner.lock().unwrap_or_else(|e| e.into_inner())
    }

    fn sink(&self) -> Arc<dyn LocalSink> {
        self.sink.get().expect("Local::start ran").clone()
    }

    /// Serves links and datagrams, reporting to `sink`, from now on.
    pub fn start(self: &Arc<Self>, tcp: tokio::net::TcpListener, sink: Arc<dyn LocalSink>) {
        if self.sink.set(sink).is_err() {
            panic!("Local::start twice");
        }
        let local = self.clone();
        tokio::spawn(async move {
            loop {
                match tcp.accept().await {
                    Ok((stream, _)) => {
                        let id = local.next_link.fetch_add(1, Ordering::Relaxed);
                        tokio::spawn(local.clone().serve(id, stream));
                    }
                    Err(e) => {
                        eprintln!("sfxt-bridge: link accept: {e}");
                        tokio::time::sleep(Duration::from_millis(10)).await;
                    }
                }
            }
        });
        let local = self.clone();
        tokio::spawn(async move {
            let mut buf = vec![0u8; DATAGRAM_BUFFER];
            loop {
                match local.udp.recv_from(&mut buf).await {
                    Ok((n, from)) => {
                        if let Some((header, payload)) = DatagramHeader::parse(&buf[..n]) {
                            local.sink().datagram(from, header, payload);
                        }
                    }
                    Err(e) => transient(e).await,
                }
            }
        });
    }

    async fn serve(self: Arc<Self>, id: LinkId, stream: TcpStream) {
        let _ = stream.set_nodelay(true);
        let (read, write) = stream.into_split();
        let (tx, rx) = mpsc::unbounded_channel();
        tokio::spawn(write_loop::<OwnedWriteHalf>(write, rx));
        {
            let mut inner = self.lock();
            if inner.link.is_some() {
                drop(inner);
                eprintln!("sfxt-bridge: a second xlive link while one is open: refused");
                if let Ok(bytes) = Frame::Deny(DenyReason::Full).encode(Direction::ToXlive) {
                    let _ = tx.send(Write::Bytes(bytes));
                }
                let _ = tx.send(Write::Close);
                return;
            }
            inner.link = Some((id, tx));
        }
        self.sink().linked(id);
        let mut reader = FrameReader::new(read, Direction::ToBridge);
        loop {
            match reader.next().await {
                Ok(Some(frame)) => {
                    if !self.is_current(id) {
                        break; // closed by `close`
                    }
                    self.sink().frame(id, frame);
                }
                end => {
                    if let Err(e) = end {
                        if !matches!(&e, LinkError::Io(_)) {
                            eprintln!("sfxt-bridge: link {id}: {e}");
                        }
                    }
                    break;
                }
            }
        }
        self.close(id);
        self.sink().unlinked(id);
    }

    fn is_current(&self, id: LinkId) -> bool {
        self.lock().link.as_ref().is_some_and(|(l, _)| *l == id)
    }

    /// A frame to the link, if it is still the one served.
    pub fn send(&self, id: LinkId, frame: &Frame) {
        match frame.encode(Direction::ToXlive) {
            Ok(bytes) => {
                if let Some((l, tx)) = &self.lock().link {
                    if *l == id {
                        let _ = tx.send(Write::Bytes(bytes));
                    }
                }
            }
            Err(e) => eprintln!(
                "sfxt-bridge: link {id}: frame 0x{:02x}: {e}",
                frame.type_byte()
            ),
        }
    }

    /// Ends the link once what was sent to it is out; its datagram address goes with it.
    pub fn close(&self, id: LinkId) {
        let mut inner = self.lock();
        if inner.link.as_ref().is_some_and(|(l, _)| *l == id) {
            if let Some((_, tx)) = inner.link.take() {
                let _ = tx.send(Write::Close);
            }
            inner.xlive_udp = None;
        }
    }

    /// The xlive's REGISTER from `from`: kept, and echoed with its seat.
    pub fn register(&self, from: SocketAddr, seat: u8) {
        self.lock().xlive_udp = Some(from);
        let echo = DatagramHeader {
            kind: crate::link::DatagramKind::Register,
            seat,
            src_port: 0,
            dst_port: 0,
        };
        let _ = self.udp.try_send_to(&echo.encode(&[]), from);
    }

    /// Whether `from` is the xlive's registered datagram socket.
    pub fn is_xlive(&self, from: SocketAddr) -> bool {
        self.lock().xlive_udp == Some(from)
    }

    /// A datagram to the xlive (header seat = the source); dropped before its REGISTER.
    pub fn to_xlive(&self, header: DatagramHeader, payload: &[u8]) {
        let Some(to) = self.lock().xlive_udp else {
            return;
        };
        let _ = self.udp.try_send_to(&header.encode(payload), to);
    }

    /// Binds `B+10+seat` for a remote seat (once; a bind failure is logged and the seat has
    /// no GGPO).
    pub fn bind_ggpo(self: &Arc<Self>, seat: u8) {
        let mut inner = self.lock();
        if self.base == 0 || inner.ggpo.contains_key(&seat) {
            return;
        }
        let Some(port) = self.base.checked_add(GGPO_REMOTE_OFFSET + u16::from(seat)) else {
            return eprintln!(
                "sfxt-bridge: port base {} leaves no GGPO port for seat {seat}",
                self.base
            );
        };
        let socket = match bind_udp(port) {
            Ok(socket) => Arc::new(socket),
            Err(e) => return eprintln!("sfxt-bridge: GGPO port {port} for seat {seat}: {e}"),
        };
        let local = self.clone();
        let rx = socket.clone();
        let task = tokio::spawn(async move {
            let mut buf = vec![0u8; DATAGRAM_BUFFER];
            loop {
                match rx.recv_from(&mut buf).await {
                    Ok((n, _)) => local.sink().ggpo(seat, &buf[..n]),
                    Err(e) => transient(e).await,
                }
            }
        })
        .abort_handle();
        inner.ggpo.insert(seat, GgpoPort { socket, task });
    }

    pub fn unbind_ggpo(&self, seat: u8) {
        if let Some(port) = self.lock().ggpo.remove(&seat) {
            port.task.abort();
        }
    }

    pub fn unbind_all_ggpo(&self) {
        for (_, port) in self.lock().ggpo.drain() {
            port.task.abort();
        }
    }

    /// Seat `from`'s GGPO to the sidecar at B+9, from B+10+from (dropped without that port).
    pub fn deliver_ggpo(&self, from: u8, payload: &[u8]) {
        let Some(socket) = self.lock().ggpo.get(&from).map(|p| p.socket.clone()) else {
            return;
        };
        let to = SocketAddr::from((
            Ipv4Addr::LOCALHOST,
            self.base.saturating_add(GGPO_LOCAL_OFFSET),
        ));
        let _ = socket.try_send_to(payload, to);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn stats_line() {
        let mut s = Stats::default();
        assert_eq!(s.line(), "STATS sent 0 dropped 0 delayed_ms_mean 0.0");
        s.count(
            true,
            Decision {
                drop: true,
                due_ms: 50,
            },
            10,
        );
        s.count(
            true,
            Decision {
                drop: false,
                due_ms: 40,
            },
            10,
        );
        s.count(
            false,
            Decision {
                drop: false,
                due_ms: 80,
            },
            10,
        );
        assert_eq!((s.sent, s.dropped, s.delivered), (2, 1, 2));
        assert_eq!(s.line(), "STATS sent 2 dropped 1 delayed_ms_mean 50.0");
    }

    #[tokio::test]
    async fn ordered_keeps_order_behind_a_delayed_item() {
        let (tx, mut rx) = mpsc::unbounded_channel();
        let q = Ordered::new(move |i: u32| {
            let _ = tx.send(i);
        });
        let now = Instant::now();
        q.push(now + Duration::from_millis(30), now, 1);
        // Due now, but behind 1: queued too.
        q.push(now, now, 2);
        assert!(rx.try_recv().is_err(), "both queued");
        assert_eq!(rx.recv().await, Some(1));
        assert_eq!(rx.recv().await, Some(2));
        tokio::time::sleep(Duration::from_millis(5)).await;
        q.push(now, Instant::now(), 3);
        assert_eq!(
            rx.try_recv().ok(),
            Some(3),
            "nothing queued: delivered in push"
        );
    }
}
