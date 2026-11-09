//! `sfxt-bridge hub --link <L> [--impair <cfg>] [--seed <n>]`: the one-PC room (D7,
//! TRANSPORT §7.6). Every xlive that connects to 127.0.0.1:L is a member; the hub is the
//! seat authority (I1, HELLO.requestedSeat honoured) and the switch (route.rs) for its
//! frames and datagrams (I2). For each member i it binds `127.0.0.1:B_i+10+s` for every other
//! seat s and relays GGPO between the sidecars directly (I4): what member i's sidecar sends
//! to `B_i+10+s` arrives at `B_s+9` from `B_s+10+i`.
//!
//! Impairment (I7) is applied here, the origin of every hop, per destination seat:
//! datagrams (VDP, UDP, GGPO) are dropped or delayed, virtual TCP frames are delayed in
//! order per (sender, receiver). Control frames (MEMBER, SESSION, LINE) are not impaired;
//! over a bridge they ride their own stream. Links arm at their first GGPO datagram.
//! The MEMBER rtt a member is told for another is their round trip through that impairment
//! (DELAY: `probe_tick`, the bridges' probes without packets), not the 0 of this PC's loopback.
//!
//! stdout (I5): `LINK <L>`, `SEAT <s> <g>`, `MEMBER <s> up <name>`, `MEMBER <s> down`, and
//! at exit `STATS sent <n> dropped <n> delayed_ms_mean <x>`, where sent counts the datagrams
//! offered on armed links (the ones loss can apply to), dropped those dropped, and the mean
//! is the delay drawn for every delivered datagram. stdin: `!impair <cfg>` replaces the
//! config (and restarts the model's counters); closing it (or Ctrl+C) ends the hub. A stdin
//! that cannot be read at all (no handle) is ignored, so the hub then runs until killed.
use std::collections::HashMap;
use std::error::Error;
use std::net::{Ipv4Addr, SocketAddr};
use std::sync::atomic::{AtomicU64, Ordering};
use std::sync::mpsc as std_mpsc;
use std::sync::{Arc, Mutex, MutexGuard, OnceLock};
use std::time::Duration;

use tokio::io::{AsyncBufReadExt, BufReader};
use tokio::net::tcp::OwnedWriteHalf;
use tokio::net::{TcpStream, UdpSocket};
use tokio::sync::mpsc;
use tokio::time::Instant;

use crate::impair::{Config, DatagramClass};
use crate::link::{
    DatagramHeader, DatagramKind, Direction, Frame, FrameReader, LinkError, LinkServer,
};
use crate::local::{
    bind_udp, fine_timers, impair_command, transient, write_loop, GgpoPort, Ordered, Shaper, Write,
    DATAGRAM_BUFFER,
};
pub use crate::local::{GGPO_LOCAL_OFFSET, GGPO_REMOTE_OFFSET};
use crate::probe::{self, Rtts};
use crate::route::{ClientId, Origin, Out, Router};
use crate::seat::{SeatTable, MAX_MEMBERS};

pub const USAGE: &str = "usage: sfxt-bridge hub --link <port> [--impair <cfg>] [--seed <n>]";
/// A GGPO port that will not bind is tried again this often, this many times (about 1 s).
const GGPO_BIND_RETRY: Duration = Duration::from_millis(50);
const GGPO_BIND_ATTEMPTS: u32 = 20;

#[derive(Clone, Debug, PartialEq, Eq)]
pub struct HubArgs {
    /// 0 picks a free port (tests); `LINK` says which.
    pub link: u16,
    pub impair: Config,
    pub seed: u64,
}

/// The words after `hub`.
pub fn parse_args(args: &[String]) -> Result<HubArgs, String> {
    let mut link = None;
    let mut impair = Config::default();
    let mut seed = 0;
    let mut words = args.iter();
    while let Some(word) = words.next() {
        let mut value = || {
            words
                .next()
                .ok_or_else(|| format!("{word} needs a value\n{USAGE}"))
        };
        match word.as_str() {
            "--link" => {
                let v = value()?;
                link = Some(
                    v.parse()
                        .map_err(|_| format!("--link {v}: not a port\n{USAGE}"))?,
                );
            }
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
    let link = link.ok_or_else(|| USAGE.to_owned())?;
    Ok(HubArgs { link, impair, seed })
}

enum Line {
    Out(String),
    Err(String),
    /// The last stdout line (STATS): written after everything queued before it, then
    /// acknowledged; nothing after it is written.
    Last(String, std_mpsc::Sender<()>),
}

/// stdout and stderr lines go through one thread, in the order they were queued, so a parent
/// that is slow to read the pipes never stalls a task holding the state lock (lines queued
/// under the lock keep the router's order).
fn output() -> &'static std_mpsc::Sender<Line> {
    static OUTPUT: OnceLock<std_mpsc::Sender<Line>> = OnceLock::new();
    OUTPUT.get_or_init(|| {
        let (tx, rx) = std_mpsc::channel::<Line>();
        std::thread::spawn(move || {
            use std::io::Write;
            for line in rx {
                match line {
                    Line::Out(line) => {
                        let mut out = std::io::stdout().lock();
                        let _ = writeln!(out, "{line}");
                        let _ = out.flush();
                    }
                    Line::Err(line) => eprintln!("sfxt-bridge: hub: {line}"),
                    Line::Last(line, done) => {
                        let mut out = std::io::stdout().lock();
                        let _ = writeln!(out, "{line}");
                        let _ = out.flush();
                        let _ = done.send(());
                        return;
                    }
                }
            }
        });
        tx
    })
}

/// One line to whoever reads the hub, flushed as soon as the output thread gets to it.
fn emit(line: &str) {
    let _ = output().send(Line::Out(line.to_owned()));
}

fn log(line: &str) {
    let _ = output().send(Line::Err(line.to_owned()));
}

/// The final stdout line, once every line before it is out.
fn emit_last(line: String) {
    let (done, wait) = std_mpsc::channel();
    if output().send(Line::Last(line, done)).is_ok() {
        let _ = wait.recv();
    }
}

struct State {
    router: Router,
    /// Writers of the links that are open (seated or still saying HELLO).
    links: HashMap<ClientId, mpsc::UnboundedSender<Write>>,
    /// Virtual TCP frames from one member to another, released in order at their due times.
    streams: HashMap<(ClientId, ClientId), Ordered<Vec<u8>>>,
    shaper: Shaper,
    /// (owner seat i, remote seat s) → the socket on B_i+10+s.
    ggpo: HashMap<(u8, u8), GgpoPort>,
    /// Per member seat, its round trips to the others through the impairment (`probe_tick`).
    rtts: [Rtts; MAX_MEMBERS],
}

struct Hub {
    state: Mutex<State>,
    udp: Arc<UdpSocket>,
    next_client: AtomicU64,
}

impl Hub {
    fn lock(&self) -> MutexGuard<'_, State> {
        // A panic in one task must not take the whole room with it.
        self.state.lock().unwrap_or_else(|e| e.into_inner())
    }

    /// Carries out the router's outputs, in order, under the state lock (so two links'
    /// outputs never interleave).
    fn apply(self: &Arc<Self>, st: &mut State, outs: Vec<Out>) {
        for out in outs {
            match out {
                Out::Send { to, frame } => send(st, to, &frame),
                Out::Stream { from, to, frame } => self.stream(st, from, to, &frame),
                Out::Close(client) => {
                    if let Some(writer) = st.links.remove(&client) {
                        let _ = writer.send(Write::Close);
                    }
                }
                Out::Print(line) => emit(&line),
                Out::Log(line) => log(&line),
                Out::Joined { seat, port_base } => self.ggpo_join(st, seat, port_base),
                Out::Left { client, seat } => {
                    for rtts in &mut st.rtts {
                        rtts.forget(seat);
                    }
                    if let Some(own) = st.rtts.get_mut(usize::from(seat)) {
                        own.clear();
                    }
                    st.ggpo.retain(|&(i, s), port| {
                        let keep = i != seat && s != seat;
                        if !keep {
                            port.task.abort();
                        }
                        keep
                    });
                    // Queued frames still drain: dropping a sender ends its task after them.
                    st.streams.retain(|&(a, b), _| a != client && b != client);
                }
            }
        }
    }

    fn stream(self: &Arc<Self>, st: &mut State, from: Origin, to: Origin, frame: &Frame) {
        let bytes = match frame.encode(Direction::ToXlive) {
            Ok(bytes) => bytes,
            Err(e) => return log(&format!("seat {} -> {}: {e}", from.seat, to.seat)),
        };
        let Some(writer) = st.links.get(&to.client) else {
            return;
        };
        let key = (from.client, to.client);
        st.shaper
            .stream_item(&mut st.streams, key, (from.seat, to.seat), bytes, || {
                let writer = writer.clone();
                move |bytes| {
                    let _ = writer.send(Write::Bytes(bytes));
                }
            });
    }

    /// One datagram from seat src to seat dst through the impairment, sent from `socket`.
    #[allow(clippy::too_many_arguments)]
    fn datagram(
        &self,
        st: &mut State,
        src: u8,
        dst: u8,
        class: DatagramClass,
        socket: &Arc<UdpSocket>,
        to: SocketAddr,
        bytes: &[u8],
    ) {
        let Some(at) = st.shaper.datagram(src, dst, class) else {
            return;
        };
        if at <= Instant::now() {
            let _ = socket.try_send_to(bytes, to);
        } else {
            // Weak: a GGPO port must come free when its member leaves, not after the delay
            // (a fast rejoin binds it again); a datagram to a member who left is dropped.
            let socket = Arc::downgrade(socket);
            let bytes = bytes.to_vec();
            tokio::spawn(async move {
                tokio::time::sleep_until(at).await;
                if let Some(socket) = socket.upgrade() {
                    let _ = socket.send_to(&bytes, to).await;
                }
            });
        }
    }

    /// A member joined: its ports for every other member, and theirs for it.
    fn ggpo_join(self: &Arc<Self>, st: &mut State, seat: u8, base: u16) {
        for (other, _, other_base) in st.router.members() {
            if other != seat {
                self.ggpo_bind(st, seat, base, other, 0);
                self.ggpo_bind(st, other, other_base, seat, 0);
            }
        }
    }

    /// Binds `127.0.0.1:base+10+remote` for the member at `owner`. A port still held (a
    /// fast rejoin, before the old socket's last holder lets go) is tried again every
    /// GGPO_BIND_RETRY, off the lock, for as long as the same member pair stands.
    fn ggpo_bind(self: &Arc<Self>, st: &mut State, owner: u8, base: u16, remote: u8, attempt: u32) {
        if base == 0 || st.ggpo.contains_key(&(owner, remote)) {
            return;
        }
        let Some(port) = base.checked_add(GGPO_REMOTE_OFFSET + u16::from(remote)) else {
            return log(&format!(
                "seat {owner}: port base {base} leaves no GGPO port for seat {remote}"
            ));
        };
        let socket = match bind_udp(port) {
            Ok(socket) => Arc::new(socket),
            Err(_) if attempt < GGPO_BIND_ATTEMPTS => {
                let hub = self.clone();
                tokio::spawn(async move {
                    tokio::time::sleep(GGPO_BIND_RETRY).await;
                    let mut st = hub.lock();
                    let same_pair = st.router.port_base(owner) == Some(base)
                        && st.router.port_base(remote).is_some();
                    if same_pair {
                        hub.ggpo_bind(&mut st, owner, base, remote, attempt + 1);
                    }
                });
                return;
            }
            Err(e) => {
                return log(&format!(
                    "seat {owner}: GGPO port {port} for seat {remote}: {e}"
                ))
            }
        };
        let hub = self.clone();
        let rx = socket.clone();
        let task = tokio::spawn(async move {
            let mut buf = vec![0u8; DATAGRAM_BUFFER];
            loop {
                match rx.recv_from(&mut buf).await {
                    Ok((n, _)) => hub.ggpo_packet(owner, remote, &buf[..n]),
                    Err(e) => transient(e).await,
                }
            }
        })
        .abort_handle();
        st.ggpo.insert((owner, remote), GgpoPort { socket, task });
    }

    /// Member `from`'s sidecar sent this to its port for seat `to`: on to seat `to`'s sidecar
    /// at B_to+9, from B_to+10+from.
    fn ggpo_packet(&self, from: u8, to: u8, data: &[u8]) {
        let mut st = self.lock();
        let Some(socket) = st.ggpo.get(&(to, from)).map(|p| p.socket.clone()) else {
            return;
        };
        let Some(base) = st.router.port_base(to) else {
            return;
        };
        let dest = SocketAddr::from((Ipv4Addr::LOCALHOST, base.saturating_add(GGPO_LOCAL_OFFSET)));
        self.datagram(&mut st, from, to, DatagramClass::Ggpo, &socket, dest, data);
    }

    /// Every `PROBE_EVERY`: a round trip between every ordered pair of members (a, b), as the
    /// bridges probe it (`probe.rs`), with no packet: a's leg is due when the impairment says
    /// for a probe from a to b, b's answer leaves then and is due when it says for one from b
    /// to a. Either leg dropped: no sample. Every second (`report`) a's MEMBER for b carries it.
    fn probe_tick(self: &Arc<Self>) {
        let mut st = self.lock();
        let members: Vec<(u8, u8)> = st
            .router
            .members()
            .into_iter()
            .filter_map(|(s, ..)| Some((s, st.router.gen(s)?)))
            .collect();
        let sent = Instant::now();
        for &(a, gen_a) in &members {
            for &(b, gen_b) in &members {
                if a == b {
                    continue;
                }
                let Some(there) = st.shaper.probe(a, b) else {
                    continue;
                };
                let stamp = st.rtts[usize::from(a)].stamp(sent);
                let hub = self.clone();
                tokio::spawn(async move {
                    tokio::time::sleep_until(there).await;
                    let same = |st: &State| {
                        st.router.gen(a) == Some(gen_a) && st.router.gen(b) == Some(gen_b)
                    };
                    let back = {
                        let mut st = hub.lock();
                        if !same(&st) {
                            return;
                        }
                        st.shaper.probe(b, a)
                    };
                    let Some(back) = back else {
                        return;
                    };
                    tokio::time::sleep_until(back).await;
                    let mut st = hub.lock();
                    if same(&st) {
                        st.rtts[usize::from(a)].pong(b, stamp, Instant::now());
                    }
                });
            }
        }
    }

    /// Every second: the round trips in each member's MEMBER frames (`Router::update_pair_rtts`).
    fn report(self: &Arc<Self>) {
        let mut st = self.lock();
        let now = Instant::now();
        let mut pairs = Vec::new();
        for (a, client, _) in st.router.members() {
            for (b, ms) in st.rtts[usize::from(a)].all(now) {
                pairs.push((client, b, ms));
            }
        }
        let outs = st.router.update_pair_rtts(&pairs);
        self.apply(&mut st, outs);
    }

    /// One datagram on the link's UDP port.
    fn link_datagram(&self, from: SocketAddr, bytes: &[u8]) {
        let Some((header, payload)) = DatagramHeader::parse(bytes) else {
            return;
        };
        let mut st = self.lock();
        let class = match header.kind {
            DatagramKind::Register => {
                if st.router.register_udp(header.seat, from) {
                    let echo = DatagramHeader {
                        kind: DatagramKind::Register,
                        seat: header.seat,
                        src_port: 0,
                        dst_port: 0,
                    };
                    let _ = self.udp.try_send_to(&echo.encode(&[]), from);
                }
                return;
            }
            DatagramKind::Vdp => DatagramClass::Vdp,
            DatagramKind::Udp => DatagramClass::Udp,
        };
        let Some((src, targets)) = st.router.datagram_route(from, header.seat) else {
            return;
        };
        let incoming = DatagramHeader {
            seat: src,
            ..header
        };
        let bytes = incoming.encode(payload);
        for (dst, addr) in targets {
            self.datagram(&mut st, src, dst, class, &self.udp, addr, &bytes);
        }
    }
}

fn send_bytes(st: &State, to: ClientId, bytes: Vec<u8>) {
    if let Some(writer) = st.links.get(&to) {
        let _ = writer.send(Write::Bytes(bytes));
    }
}

fn send(st: &State, to: ClientId, frame: &Frame) {
    match frame.encode(Direction::ToXlive) {
        Ok(bytes) => send_bytes(st, to, bytes),
        Err(e) => log(&format!(
            "link {to}: frame 0x{:02x}: {e}",
            frame.type_byte()
        )),
    }
}

/// One xlive's link, from its connection until it ends.
async fn serve(hub: Arc<Hub>, client: ClientId, stream: TcpStream) {
    let _ = stream.set_nodelay(true);
    let (read, write) = stream.into_split();
    let (tx, rx) = mpsc::unbounded_channel();
    tokio::spawn(write_loop::<OwnedWriteHalf>(write, rx));
    hub.lock().links.insert(client, tx);
    let mut reader = FrameReader::new(read, Direction::ToBridge);
    loop {
        let next = reader.next().await;
        let mut st = hub.lock();
        match next {
            Ok(Some(frame)) => {
                let outs = st.router.frame(client, frame);
                hub.apply(&mut st, outs);
                if !st.links.contains_key(&client) {
                    return; // closed by the router (BYE, DENY, a protocol error)
                }
            }
            end => {
                if let Err(e) = end {
                    if !matches!(&e, LinkError::Io(_)) {
                        log(&format!("link {client}: {e}"));
                    }
                }
                let outs = st.router.leave(client);
                hub.apply(&mut st, outs);
                hub.apply(&mut st, vec![Out::Close(client)]);
                return;
            }
        }
    }
}

/// `sfxt-bridge hub ...`: runs until stdin closes or Ctrl+C, then prints STATS and exits.
pub async fn main(args: &[String]) -> Result<(), Box<dyn Error>> {
    let args = parse_args(args)?;
    fine_timers();
    let server = LinkServer::bind(args.link).await?;
    let udp = Arc::new(server.udp);
    let hub = Arc::new(Hub {
        state: Mutex::new(State {
            router: Router::new(SeatTable::random()),
            links: HashMap::new(),
            streams: HashMap::new(),
            shaper: Shaper::new(args.impair, args.seed, log),
            ggpo: HashMap::new(),
            rtts: Default::default(),
        }),
        udp: udp.clone(),
        next_client: AtomicU64::new(1),
    });
    emit(&format!("LINK {}", server.port));
    let probes = hub.clone();
    tokio::spawn(async move {
        let mut every = tokio::time::interval(probe::PROBE_EVERY);
        every.set_missed_tick_behavior(tokio::time::MissedTickBehavior::Delay);
        let mut n = 0u64;
        loop {
            every.tick().await;
            probes.probe_tick();
            n += 1;
            if n.is_multiple_of(4) {
                probes.report();
            }
        }
    });

    let tcp = server.tcp;
    let accept = hub.clone();
    tokio::spawn(async move {
        loop {
            match tcp.accept().await {
                Ok((stream, _)) => {
                    let client = accept.next_client.fetch_add(1, Ordering::Relaxed);
                    tokio::spawn(serve(accept.clone(), client, stream));
                }
                Err(e) => {
                    log(&format!("accept: {e}"));
                    tokio::time::sleep(Duration::from_millis(10)).await;
                }
            }
        }
    });

    let datagrams = hub.clone();
    tokio::spawn(async move {
        let mut buf = vec![0u8; DATAGRAM_BUFFER];
        loop {
            match udp.recv_from(&mut buf).await {
                Ok((n, from)) => datagrams.link_datagram(from, &buf[..n]),
                Err(e) => transient(e).await,
            }
        }
    });

    control(&hub).await;
    let stats = hub.lock().shaper.stats.line();
    emit_last(stats);
    // Not a return: the runtime would wait for the stdin reader's blocking read.
    std::process::exit(0);
}

/// Reads stdin until it closes or Ctrl+C.
async fn control(hub: &Arc<Hub>) {
    let mut stdin = BufReader::new(tokio::io::stdin()).lines();
    let mut readable = true;
    loop {
        tokio::select! {
            line = stdin.next_line(), if readable => match line {
                // The bridges' other commands (!public, !private) mean nothing here.
                Ok(Some(line)) => impair_command(&mut hub.lock().shaper, line.trim()),
                Ok(None) => return,
                Err(e) => {
                    log(&format!("stdin: {e}; running until Ctrl+C"));
                    readable = false;
                }
            },
            _ = tokio::signal::ctrl_c() => return,
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    fn words(s: &str) -> Vec<String> {
        s.split_whitespace().map(str::to_owned).collect()
    }

    #[test]
    fn arguments() {
        let a = parse_args(&words("--link 16900")).unwrap();
        assert_eq!((a.link, a.seed, a.impair.rules.len()), (16900, 0, 0));
        let a = parse_args(&words(
            "--impair *:delay=50,jitter=10,loss=1 --seed 7 --link 0",
        ))
        .unwrap();
        assert_eq!((a.link, a.seed, a.impair.rules.len()), (0, 7, 1));
        assert_eq!(a.impair.rules[0].delay_ms, 50);
        for bad in [
            "",
            "--link",
            "--link x",
            "--link 70000",
            "--link 1 --seed -1",
            "--link 1 --impair 9:delay=1",
            "--link 1 extra",
        ] {
            assert!(parse_args(&words(bad)).is_err(), "{bad}");
        }
    }
}
