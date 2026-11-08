//! `sfxt-bridge host --base <B>` and `join <ticket|code> --base <B>` (BUILD_PLAN BR2): one
//! bridge per game instance, the room a QUIC star over Iroh (I3), every bridge the I2 server
//! of its own xlive on L (`SFXT_LINK_PORT`, else B) and the owner of its sidecar's GGPO ports
//! B+10+s (I4).
//!
//! - The host is the room's switch: a `Router` whose links are its own xlive (seat 0, kept
//!   for it) and one control stream per guest xlive. A guest's virtual TCP streams and
//!   datagrams are that link's too, translated at the host's edge: a stream the guest opens
//!   is a TCP_OPEN, the answer byte is ACCEPTED or REFUSED, bytes are TCP_DATA, a finish is
//!   FIN, a reset RESET; a TCP_INCOMING for a guest opens a stream to it. So the host relays
//!   guest⇄guest by the router, as the hub does, and member down resets streams, sends
//!   MEMBER down and drops sessions in the router's order.
//! - A guest translates its xlive's TCP_* frames to and from streams on its one hop, sends
//!   one datagram per destination seat (an `ALL_OTHERS` datagram is fanned out here, so the
//!   impairment can be applied per destination), and passes control frames through.
//! - Impairment (I7) is applied at the origin only: a host or guest impairs what its own
//!   xlive and sidecar send; the host forwards a guest's traffic as it came. Datagrams are
//!   delayed or dropped, stream operations (open answer, data, FIN) are delayed in order per
//!   destination. Opening a stream is not delayed.
//! - RTT: the host measures each guest's hop (QUIC `rtt()` on the selected path) every
//!   second; the router tells each receiver the sum of both hops.
//! - The host leaving (stdin closed) closes every connection. A guest that loses its host
//!   prints `MEMBER 0 down` (and every other member down), tells its xlive, and exits after
//!   2 s. Every mode prints `STATS` at exit.
//! - `--local`: no relays and no discovery, the ticket is `node-id@127.0.0.1:port`, and no
//!   short code or public list (both need the internet).
use std::collections::{BTreeMap, HashMap};
use std::error::Error;
use std::hash::Hash;
use std::net::SocketAddr;
use std::sync::atomic::{AtomicBool, AtomicU64, Ordering};
use std::sync::{Arc, Mutex, MutexGuard, OnceLock};
use std::time::Duration;

use bytes::Bytes;
use iroh::endpoint::{Connection, RecvStream, SendStream, VarInt};
use iroh::Endpoint;
use tokio::io::{AsyncBufReadExt, AsyncReadExt, BufReader};
use tokio::sync::mpsc;
use tokio::time::Instant;

use crate::impair::{Arming, Config, DatagramClass, Impairer};
use crate::link::{
    DatagramHeader, DatagramKind, DenyReason, Direction, Frame, FrameReader, LinkError, Member,
    TcpIncoming, TcpOpen, TcpSignal, ALL_OTHERS, BRIDGE_CONN_BIT, RTT_UNKNOWN,
};
use crate::local::{
    emit, fine_timers, write_loop, LinkId, Local, LocalSink, Ordered, Stats, Write,
};
use crate::quic_link::{
    self, NetDatagram, NetKind, Role, StreamEvent, StreamOp, StreamOpen, CLOSE_LEFT, OPEN_HEADER,
};
use crate::route::{ClientId, Origin, Out, Router};
use crate::seat::{SeatTable, MAX_MEMBERS};
use crate::{rooms, short};

mod guest;
mod host;

pub const USAGE: &str =
    "usage: sfxt-bridge host --base <B> [--local] [--impair <cfg>] [--seed <n>] \
| join <ticket|code> --base <B> [--local] [--impair <cfg>] [--seed <n>]";
/// The host's own xlive (TRANSPORT §7.2).
pub const HOST_SEAT: u8 = 0;
/// A guest that lost its host exits this long after saying so.
const HOST_GONE_EXIT: Duration = Duration::from_secs(2);
/// How long closes get to go out before the process exits.
const CLOSE_GRACE: Duration = Duration::from_millis(300);
const CONNECT_TIMEOUT: Duration = Duration::from_secs(30);
/// Guest control links are numbered from here, below them are the host's own xlive links.
const GUEST_CLIENTS: ClientId = 1 << 32;

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct NetArgs {
    /// The join target (ticket or short code); None for host.
    pub target: Option<String>,
    pub base: u16,
    /// L: `SFXT_LINK_PORT`, else B.
    pub link: u16,
    pub local: bool,
    pub impair: Config,
    pub seed: u64,
}

/// Whether the words after the binary name are this mode's (`--base`), not the legacy one's.
pub fn is_net(args: &[String]) -> bool {
    matches!(args.first().map(String::as_str), Some("host" | "join"))
        && args.iter().any(|a| a == "--base")
}

/// The words after `host` or `join`; `link_env` is `SFXT_LINK_PORT`.
pub fn parse_args(join: bool, args: &[String], link_env: Option<&str>) -> Result<NetArgs, String> {
    let mut words = args.iter();
    let target = if join {
        Some(words.next().ok_or(USAGE)?.clone())
    } else {
        None
    };
    let (mut base, mut local, mut impair, mut seed) = (None, false, Config::default(), 0);
    while let Some(word) = words.next() {
        let mut value = || {
            words
                .next()
                .ok_or_else(|| format!("{word} needs a value\n{USAGE}"))
        };
        match word.as_str() {
            "--base" => {
                let v = value()?;
                base = Some(
                    v.parse()
                        .map_err(|_| format!("--base {v}: not a port\n{USAGE}"))?,
                );
            }
            "--local" => local = true,
            "--impair" => {
                let v = value()?;
                impair = Config::parse(v).map_err(|e| format!("--impair {v}: {e}"))?;
            }
            "--seed" => {
                let v = value()?;
                seed = v
                    .parse()
                    .map_err(|_| format!("--seed {v}: not a number\n{USAGE}"))?;
            }
            _ => return Err(format!("unknown argument {word}\n{USAGE}")),
        }
    }
    let base: u16 = base.ok_or(USAGE)?;
    let link = match link_env.map(str::trim).filter(|v| !v.is_empty()) {
        Some(v) => v
            .parse()
            .map_err(|_| format!("SFXT_LINK_PORT={v}: not a port"))?,
        None => base,
    };
    Ok(NetArgs {
        target,
        base,
        link,
        local,
        impair,
        seed,
    })
}

fn log(line: &str) {
    eprintln!("sfxt-bridge: {line}");
}

fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    // A panic in one task must not take the whole room with it.
    m.lock().unwrap_or_else(|e| e.into_inner())
}

fn class(kind: NetKind) -> DatagramClass {
    match kind {
        NetKind::Vdp => DatagramClass::Vdp,
        NetKind::Udp => DatagramClass::Udp,
        NetKind::Ggpo => DatagramClass::Ggpo,
    }
}

/// The I2 datagram kind of an I3 one (GGPO has none: it goes to the sidecar).
fn link_kind(kind: NetKind) -> Option<DatagramKind> {
    match kind {
        NetKind::Vdp => Some(DatagramKind::Vdp),
        NetKind::Udp => Some(DatagramKind::Udp),
        NetKind::Ggpo => None,
    }
}

fn net_kind(kind: DatagramKind) -> Option<NetKind> {
    match kind {
        DatagramKind::Vdp => Some(NetKind::Vdp),
        DatagramKind::Udp => Some(NetKind::Udp),
        DatagramKind::Register => None,
    }
}

type Ops = mpsc::UnboundedSender<StreamOp>;

/// The impairment at this origin and its STATS.
struct Shaper {
    impair: Impairer,
    stats: Stats,
    seed: u64,
    start: Instant,
}

impl Shaper {
    fn new(config: Config, seed: u64) -> Self {
        if !config.rules.is_empty() {
            log(&format!("impair {config} seed {seed}"));
        }
        Self {
            impair: Impairer::new(config, seed, Arming::FirstGgpo),
            stats: Stats::default(),
            seed,
            start: Instant::now(),
        }
    }

    fn set(&mut self, config: Config) {
        log(&format!("impair {config} seed {}", self.seed));
        self.impair = Impairer::new(config, self.seed, Arming::FirstGgpo);
    }

    fn now_ms(&self) -> u64 {
        self.start.elapsed().as_millis() as u64
    }

    fn at(&self, ms: u64) -> Instant {
        self.start + Duration::from_millis(ms)
    }

    /// One datagram this origin sends: when it is due, or None: dropped.
    fn datagram(&mut self, src: u8, dst: u8, kind: NetKind) -> Option<Instant> {
        let now_ms = self.now_ms();
        let decision = self.impair.datagram(src, dst, class(kind), now_ms);
        let armed = self.impair.armed(src, dst);
        self.stats.count(armed, decision, now_ms);
        (!decision.drop).then(|| self.at(decision.due_ms))
    }

    /// One stream operation this origin sends to dst, in order behind the earlier ones on the
    /// same queue.
    fn stream_op<K: Hash + Eq>(
        &mut self,
        queues: &mut HashMap<K, Ordered<(Ops, StreamOp)>>,
        key: K,
        (src, dst): (u8, u8),
        ops: Ops,
        op: StreamOp,
    ) {
        let queue = queues.entry(key).or_insert_with(|| {
            Ordered::new(|(ops, op): (Ops, StreamOp)| {
                let _ = ops.send(op);
            })
        });
        let now_ms = self.now_ms();
        let due_ms = self.impair.stream_chunk(src, dst, now_ms, &mut queue.clock);
        if let Some((ops, op)) = queue.push(self.at(due_ms), self.at(now_ms), (ops, op)) {
            let _ = ops.send(op);
        }
    }
}

/// A datagram to the peer when it is due.
fn send_at(conn: &Connection, bytes: Bytes, due: Instant, logged: &Arc<AtomicBool>) {
    if due <= Instant::now() {
        return quic_link::send_datagram(conn, bytes, logged);
    }
    let (conn, logged) = (conn.clone(), logged.clone());
    tokio::spawn(async move {
        tokio::time::sleep_until(due).await;
        quic_link::send_datagram(&conn, bytes, &logged);
    });
}

/// What a stream event is as a TCP frame for the connection, and whether it ends it.
fn event_frame(conn: u32, event: StreamEvent) -> (Frame, bool) {
    match event {
        StreamEvent::Answer(true) => (Frame::Tcp(TcpSignal::Accepted, conn), false),
        StreamEvent::Answer(false) => (Frame::Tcp(TcpSignal::Refused, conn), true),
        StreamEvent::Data(bytes) => (Frame::TcpData { conn, bytes }, false),
        StreamEvent::Fin => (Frame::Tcp(TcpSignal::Fin, conn), false),
        StreamEvent::Reset => (Frame::Tcp(TcpSignal::Reset, conn), true),
    }
}

/// What a TCP frame asks of the connection's stream, and whether it ends it. None: not a
/// stream operation (OPEN, INCOMING).
fn frame_op(frame: Frame) -> Option<(u32, StreamOp, bool)> {
    Some(match frame {
        Frame::Tcp(TcpSignal::Accepted, conn) => (conn, StreamOp::Answer(true), false),
        Frame::Tcp(TcpSignal::Refused, conn) => (conn, StreamOp::Answer(false), true),
        Frame::TcpData { conn, bytes } => (conn, StreamOp::Data(bytes), false),
        Frame::Tcp(TcpSignal::Fin, conn) => (conn, StreamOp::Fin, false),
        Frame::Tcp(TcpSignal::Reset, conn) => (conn, StreamOp::Reset, true),
        _ => return None,
    })
}

/// A virtual TCP connection's stream, as the side that owns it keeps it.
struct StreamEntry {
    /// Tells a stale event (from a stream that ended) from the live one with the same id.
    key: u64,
    ops: Ops,
}

/// Opens a stream on `conn` with the header and runs it as the opener (a failed open is a
/// refusal), then reports its end.
fn open_stream(
    conn: Connection,
    header: StreamOpen,
    ops: mpsc::UnboundedReceiver<StreamOp>,
    on: Arc<dyn Fn(StreamEvent) + Send + Sync>,
    done: impl FnOnce() + Send + 'static,
) {
    tokio::spawn(async move {
        let opened = async {
            let (mut send, recv) = conn.open_bi().await.ok()?;
            send.write_all(&header.encode()).await.ok()?;
            Some((send, recv))
        };
        match opened.await {
            Some((send, recv)) => quic_link::run_stream(send, recv, Role::Opener, ops, on).await,
            None => on(StreamEvent::Answer(false)),
        }
        done();
    });
}

/// Runs a stream's pump and reports its end.
fn spawn_stream(
    send: SendStream,
    recv: RecvStream,
    role: Role,
    ops: mpsc::UnboundedReceiver<StreamOp>,
    on: Arc<dyn Fn(StreamEvent) + Send + Sync>,
    done: impl FnOnce() + Send + 'static,
) {
    tokio::spawn(async move {
        quic_link::run_stream(send, recv, role, ops, on).await;
        done();
    });
}

/// Reads the rest of a stream's open header after its first two bytes.
async fn open_header(first: [u8; 2], recv: &mut RecvStream) -> Option<StreamOpen> {
    let mut b = [0u8; OPEN_HEADER];
    b[..2].copy_from_slice(&first);
    recv.read_exact(&mut b[2..]).await.ok()?;
    StreamOpen::parse(&b)
}

fn refuse_stream(mut send: SendStream) {
    let _ = send.reset(VarInt::from_u32(0));
}

/// `!impair <cfg>` (I5): the origin's new config; its counters start again.
fn impair_command(shaper: &mut Shaper, line: &str) {
    let Some(cfg) = line.strip_prefix("!impair") else {
        return;
    };
    match Config::parse(cfg) {
        Ok(config) => shaper.set(config),
        Err(e) => log(&format!("!impair{cfg}: {e}")),
    }
}

// ----------------------------------------------------------------------------------------
// Shared: stdin, the public list, the end

/// What a mode does once a second while it runs, and once as it ends (the host: its public
/// listing).
trait Ticker {
    async fn tick(&mut self) {}
    async fn end(&mut self) {}
}

impl Ticker for () {}

/// Reads stdin until it closes or Ctrl+C (I5: close = leave), handing each line to
/// `command`, and runs `ticker` once a second.
async fn control_loop(command: impl Fn(&str), mut ticker: impl Ticker) {
    let mut stdin = BufReader::new(tokio::io::stdin()).lines();
    let mut readable = true;
    let mut tick = tokio::time::interval(Duration::from_secs(1));
    loop {
        tokio::select! {
            line = stdin.next_line(), if readable => match line {
                Ok(Some(line)) => command(line.trim()),
                Ok(None) => break,
                Err(e) => {
                    log(&format!("stdin: {e}; running until Ctrl+C"));
                    readable = false;
                }
            },
            _ = tick.tick() => ticker.tick().await,
            _ = tokio::signal::ctrl_c() => break,
        }
    }
    ticker.end().await;
}

/// Lets the closes go out, prints STATS and exits (a return would wait for stdin's blocking
/// read).
async fn finish(endpoint: &Endpoint, stats: &str) -> Result<(), Box<dyn Error>> {
    tokio::time::sleep(CLOSE_GRACE).await;
    let _ = tokio::time::timeout(Duration::from_secs(1), endpoint.close()).await;
    emit(stats);
    std::process::exit(0);
}

/// `sfxt-bridge host|join ... --base <B> ...`.
pub async fn main(args: &[String]) -> Result<(), Box<dyn Error>> {
    let join_mode = args.first().map(String::as_str) == Some("join");
    let link_env = std::env::var("SFXT_LINK_PORT").ok();
    let args = parse_args(join_mode, &args[1..], link_env.as_deref())?;
    fine_timers();
    if join_mode {
        guest::join(args).await
    } else {
        host::host(args).await
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn words(s: &str) -> Vec<String> {
        s.split_whitespace().map(str::to_owned).collect()
    }

    #[test]
    fn mode_by_base() {
        assert!(is_net(&words("host --base 17000")));
        assert!(is_net(&words("join abc --base 17000 --local")));
        assert!(!is_net(&words("host 7000")), "legacy host");
        assert!(!is_net(&words("join abc 7000")), "legacy join");
        assert!(!is_net(&words("hub --base 1")));
    }

    #[test]
    fn arguments() {
        let a = parse_args(false, &words("--base 17000"), None).unwrap();
        assert_eq!(
            (a.target, a.base, a.link, a.local, a.seed),
            (None, 17000, 17000, false, 0)
        );
        let a = parse_args(
            true,
            &words("t@127.0.0.1:1 --local --impair *:delay=50,loss=3 --seed 7 --base 17100"),
            Some("16900"),
        )
        .unwrap();
        assert_eq!(a.target.as_deref(), Some("t@127.0.0.1:1"));
        assert_eq!((a.base, a.link, a.local, a.seed), (17100, 16900, true, 7));
        assert_eq!(a.impair.rules[0].delay_ms, 50);
        for (join, bad) in [
            (false, ""),
            (false, "--local"),
            (false, "--base x"),
            (false, "--base 1 --impair 9:delay=1"),
            (false, "--base 1 extra"),
            (true, ""),
            (true, "t --seed 1"),
        ] {
            assert!(parse_args(join, &words(bad), None).is_err(), "{bad}");
        }
        assert!(parse_args(false, &words("--base 1"), Some("x")).is_err());
    }

    #[test]
    fn stream_frames_and_events_pair_up() {
        assert_eq!(
            frame_op(Frame::Tcp(TcpSignal::Refused, 3)),
            Some((3, StreamOp::Answer(false), true))
        );
        assert_eq!(
            frame_op(Frame::TcpData {
                conn: 4,
                bytes: vec![1]
            }),
            Some((4, StreamOp::Data(vec![1]), false))
        );
        assert_eq!(frame_op(Frame::Bye), None);
        assert_eq!(
            event_frame(5, StreamEvent::Reset),
            (Frame::Tcp(TcpSignal::Reset, 5), true)
        );
        assert_eq!(
            event_frame(5, StreamEvent::Answer(true)),
            (Frame::Tcp(TcpSignal::Accepted, 5), false)
        );
    }
}
