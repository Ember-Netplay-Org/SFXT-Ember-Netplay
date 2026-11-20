//! The host bridge (see `net.rs`): the room's switch, a `Router` whose links are its own
//! xlive (seat 0) and one control stream per guest xlive, with each guest's streams and
//! datagrams translated to and from that link at the edge.
use super::*;

struct GuestConn {
    conn: Connection,
    /// The link of its control stream now; None between its xlive's links.
    client: Option<ClientId>,
    oversize: Arc<AtomicBool>,
}

struct HostState {
    router: Router,
    shaper: Shaper,
    /// The host's own xlive link (its router link too).
    own: Option<LinkId>,
    conns: HashMap<usize, GuestConn>,
    /// Guest control links: the connection and the control stream's writer.
    controls: HashMap<ClientId, (usize, mpsc::UnboundedSender<Write>)>,
    /// Virtual TCP on a guest hop, by (that guest's link, the connection id the router uses).
    streams: HashMap<(ClientId, u32), StreamEntry>,
    /// Stream operations from the host's xlive to a guest, by (from, to) link.
    queues: HashMap<(ClientId, ClientId), Ordered<(Ops, StreamOp)>>,
    next_key: u64,
    /// The public list: the sidecar's "<version> <name>" while it asks for it.
    public: Option<String>,
    /// The round trips from the host seat to each guest, probed end to end.
    rtts: Rtts,
}

struct Host {
    st: Mutex<HostState>,
    local: Arc<Local>,
    next_client: AtomicU64,
}

impl Host {
    fn lock(&self) -> MutexGuard<'_, HostState> {
        lock(&self.st)
    }

    fn conn_of(st: &HostState, client: ClientId) -> Option<&GuestConn> {
        st.controls.get(&client).and_then(|(c, _)| st.conns.get(c))
    }

    /// Carries out the router's outputs, in order, under the state lock.
    fn apply(self: &Arc<Self>, st: &mut HostState, outs: Vec<Out>) {
        for out in outs {
            match out {
                Out::Send { to, frame } => self.deliver(st, None, to, frame),
                Out::Stream { from, to, frame } => self.deliver(st, Some(from), to.client, frame),
                Out::Close(client) => self.close_link(st, client),
                // SEAT names this bridge's own xlive (I5), which always has the host seat; a
                // guest's SEAT is its own bridge's to print.
                Out::Print(line) if !is_other_seat(&line) => emit(&line),
                Out::Print(_) => {}
                Out::Log(line) => log(&line),
                Out::Joined { seat, .. } => {
                    if seat != HOST_SEAT {
                        self.local.bind_ggpo(seat);
                    }
                }
                Out::Left { client, seat } => {
                    if seat != HOST_SEAT {
                        self.local.unbind_ggpo(seat);
                    }
                    st.rtts.forget(seat);
                    // Dropping a stream's sender resets what it had not finished.
                    st.streams.retain(|&(c, _), _| c != client);
                    st.queues.retain(|&(a, b), _| a != client && b != client);
                }
            }
        }
    }

    fn deliver(
        self: &Arc<Self>,
        st: &mut HostState,
        from: Option<Origin>,
        to: ClientId,
        frame: Frame,
    ) {
        if st.own == Some(to) {
            return self.local.send(to, &frame);
        }
        if let Frame::TcpIncoming(incoming) = frame {
            return self.open_to_guest(st, to, incoming);
        }
        match frame_op(frame) {
            Ok((conn, op, ends)) => {
                let Some(entry) = st.streams.get(&(to, conn)) else {
                    return;
                };
                let ops = entry.ops.clone();
                if ends {
                    st.streams.remove(&(to, conn));
                }
                let own = from.filter(|f| Some(f.client) == st.own);
                match (own, st.router.seat_of(to)) {
                    (Some(f), Some(dst)) => {
                        let HostState { shaper, queues, .. } = st;
                        let key = (f.client, to);
                        shaper.stream_item(queues, key, (f.seat, dst), (ops, op), || send_op);
                    }
                    _ => send_op((ops, op)),
                }
            }
            Err(frame) => match (frame.encode(Direction::ToXlive), st.controls.get(&to)) {
                (Ok(bytes), Some((_, writer))) => {
                    let _ = writer.send(Write::Bytes(bytes));
                }
                (Err(e), _) => log(&format!(
                    "link {to}: frame 0x{:02x}: {e}",
                    frame.type_byte()
                )),
                _ => {}
            },
        }
    }

    fn close_link(&self, st: &mut HostState, client: ClientId) {
        if st.own == Some(client) {
            self.local.close(client);
            return;
        }
        if let Some((conn, writer)) = st.controls.remove(&client) {
            let _ = writer.send(Write::Close);
            if let Some(g) = st.conns.get_mut(&conn) {
                if g.client == Some(client) {
                    g.client = None;
                }
            }
        }
    }

    /// The router's TCP_INCOMING for a guest: a stream to it with the open header.
    fn open_to_guest(self: &Arc<Self>, st: &mut HostState, to: ClientId, i: TcpIncoming) {
        let (Some(conn), Some(seat)) = (Self::conn_of(st, to), st.router.seat_of(to)) else {
            return;
        };
        let conn = conn.conn.clone();
        let header = StreamOpen {
            src: i.src_seat,
            dst: seat,
            src_gen: i.src_gen,
            dst_gen: st.router.gen(seat).unwrap_or(0),
            src_port: i.src_port,
            dst_port: i.dst_port,
            conn: i.conn,
        };
        let (ops, rx) = mpsc::unbounded_channel();
        let key = st.next_key;
        st.next_key += 1;
        st.streams.insert((to, i.conn), StreamEntry { key, ops });
        let host = self.clone();
        let on: Arc<dyn Fn(StreamEvent) + Send + Sync> =
            Arc::new(move |e| host.stream_event(to, i.conn, key, e));
        let host = self.clone();
        open_stream(conn, header, rx, on, move || {
            host.stream_done(to, i.conn, key)
        });
    }

    /// The far end of a guest hop's stream did something: the guest's link says it.
    fn stream_event(self: &Arc<Self>, client: ClientId, conn: u32, key: u64, event: StreamEvent) {
        let mut st = self.lock();
        if st.streams.get(&(client, conn)).is_none_or(|e| e.key != key) {
            return;
        }
        let (frame, ends) = event_frame(conn, event);
        if ends {
            st.streams.remove(&(client, conn));
        }
        let outs = st.router.frame(client, frame);
        self.apply(&mut st, outs);
    }

    fn stream_done(&self, client: ClientId, conn: u32, key: u64) {
        let mut st = self.lock();
        if st
            .streams
            .get(&(client, conn))
            .is_some_and(|e| e.key == key)
        {
            st.streams.remove(&(client, conn));
        }
    }

    /// A stream a guest opened: its TCP_OPEN, once the header names that guest.
    async fn guest_stream(
        self: Arc<Self>,
        conn_id: usize,
        send: SendStream,
        mut recv: RecvStream,
        first: [u8; 2],
    ) {
        let Some(h) = open_header(first, &mut recv).await else {
            return refuse_stream(send);
        };
        let (ops, rx) = mpsc::unbounded_channel();
        let (client, key) = {
            let mut st = self.lock();
            let Some(client) = st.conns.get(&conn_id).and_then(|g| g.client) else {
                return refuse_stream(send);
            };
            let seat = st.router.seat_of(client);
            if seat != Some(h.src)
                || st.router.gen(h.src) != Some(h.src_gen)
                || st.streams.contains_key(&(client, h.conn))
            {
                drop(st);
                log(&format!(
                    "seat {:?}: a stream open that is not its own: refused",
                    seat
                ));
                return refuse_stream(send);
            }
            let key = st.next_key;
            st.next_key += 1;
            st.streams
                .insert((client, h.conn), StreamEntry { key, ops });
            let open = TcpOpen {
                conn: h.conn,
                src_port: h.src_port,
                dst_seat: h.dst,
                dst_port: h.dst_port,
            };
            let outs = st.router.frame(client, Frame::TcpOpen(open));
            self.apply(&mut st, outs);
            (client, key)
        };
        let host = self.clone();
        let on: Arc<dyn Fn(StreamEvent) + Send + Sync> =
            Arc::new(move |e| host.stream_event(client, h.conn, key, e));
        let host = self.clone();
        spawn_stream(send, recv, Role::Acceptor, rx, on, move || {
            host.stream_done(client, h.conn, key)
        });
    }

    /// A guest's control stream: a new link of the router, until it ends.
    async fn control(
        self: Arc<Self>,
        conn_id: usize,
        send: SendStream,
        recv: RecvStream,
        first: [u8; 2],
    ) {
        let client = self.next_client.fetch_add(1, Ordering::Relaxed);
        let (writer, rx) = mpsc::unbounded_channel();
        tokio::spawn(write_loop(send, rx));
        {
            let mut st = self.lock();
            let Some(g) = st.conns.get_mut(&conn_id) else {
                return;
            };
            let rtt = quic_link::rtt_ms(&g.conn);
            // One xlive per guest: a new control stream replaces the last one.
            if let Some(old) = g.client.replace(client) {
                let outs = st.router.leave(old);
                self.apply(&mut st, outs);
                self.close_link(&mut st, old);
            }
            st.controls.insert(client, (conn_id, writer));
            if let Some(ms) = rtt {
                st.router.update_rtt(client, ms);
            }
        }
        let mut reader = FrameReader::new((&first[..]).chain(recv), Direction::ToBridge);
        loop {
            let next = reader.next().await;
            let mut st = self.lock();
            if st.controls.contains_key(&client) {
                let outs = match next {
                    // Streams and datagrams carry the rest; a TCP frame here is a protocol error.
                    Ok(Some(
                        frame @ (Frame::Hello(_)
                        | Frame::SessionPut(_)
                        | Frame::SessionDel { .. }
                        | Frame::Line { .. }
                        | Frame::Bye),
                    )) => st.router.frame(client, frame),
                    Ok(Some(other)) => {
                        log(&format!(
                            "guest link {client}: frame 0x{:02x} on its control stream",
                            other.type_byte()
                        ));
                        vec![Out::Close(client)]
                    }
                    end => {
                        // A lost connection is how a guest's leave often ends it (its BYE
                        // and its close race); only a bad frame is worth a line.
                        if let Err(e @ LinkError::Decode(_) | e @ LinkError::Truncated) = end {
                            log(&format!("guest link {client}: {e}"));
                        }
                        vec![Out::Close(client)]
                    }
                };
                self.apply(&mut st, outs);
            }
            if !st.controls.contains_key(&client) {
                // Closed (BYE, DENY, an error, the stream's end) or replaced: whatever it still
                // held goes, its measured hop included.
                let outs = st.router.leave(client);
                return self.apply(&mut st, outs);
            }
        }
    }
    /// One guest connection, from its handshake until it closes.
    async fn guest(self: Arc<Self>, conn: Connection) {
        let conn_id = conn.stable_id();
        log(&format!("guest connected: {}", quic_link::describe(&conn)));
        quic_link::watch_paths(
            conn.clone(),
            format!("guest {}", conn.remote_id().fmt_short()),
            log,
        );
        let oversize = Arc::new(AtomicBool::new(false));
        self.lock().conns.insert(
            conn_id,
            GuestConn {
                conn: conn.clone(),
                client: None,
                oversize,
            },
        );
        let host = self.clone();
        quic_link::receive_datagrams(
            conn.clone(),
            Arc::new(move |b| host.guest_datagram(conn_id, &b)),
        );
        while let Ok((send, mut recv)) = conn.accept_bi().await {
            let host = self.clone();
            tokio::spawn(async move {
                let mut first = [0u8; 2];
                if recv.read_exact(&mut first).await.is_err() {
                    return;
                }
                if StreamOpen::starts(&first) {
                    host.guest_stream(conn_id, send, recv, first).await;
                } else {
                    host.control(conn_id, send, recv, first).await;
                }
            });
        }
        let mut st = self.lock();
        if let Some(GuestConn {
            client: Some(client),
            ..
        }) = st.conns.remove(&conn_id)
        {
            let outs = st.router.leave(client);
            self.apply(&mut st, outs);
            self.close_link(&mut st, client);
        }
    }

    /// A datagram from a guest: for the host's xlive or sidecar, or on to another guest.
    fn guest_datagram(&self, conn_id: usize, bytes: &Bytes) {
        let Some((h, payload)) = NetDatagram::parse(bytes) else {
            return;
        };
        let mut st = self.lock();
        let Some(client) = st.conns.get(&conn_id).and_then(|g| g.client) else {
            return;
        };
        if st.router.seat_of(client) != Some(h.src) || st.router.gen(h.src) != Some(h.src_gen) {
            return;
        }
        if h.dst == HOST_SEAT && h.kind == NetKind::Probe {
            if let Some(stamp) = st.rtts.on_probe(h.src, payload, Instant::now()) {
                self.send_probe(&mut st, h.src, Probe::Pong(stamp));
            }
            return;
        }
        if h.dst == HOST_SEAT {
            match link_kind(h.kind) {
                Some(kind) => self.local.to_xlive(
                    DatagramHeader {
                        kind,
                        seat: h.src,
                        src_port: h.src_port,
                        dst_port: h.dst_port,
                    },
                    payload,
                ),
                None => self.local.deliver_ggpo(h.src, payload),
            }
            return;
        }
        let to = st
            .router
            .client_at(h.dst)
            .and_then(|c| Self::conn_of(&st, c));
        if let Some(g) = to {
            quic_link::send_datagram(&g.conn, bytes.clone(), &g.oversize);
        }
    }

    /// A datagram the host's xlive or sidecar sends to a guest, impaired here (the origin).
    fn send_own(&self, st: &mut HostState, header: NetDatagram, payload: &[u8]) {
        let Some(due) = st
            .shaper
            .datagram(header.src, header.dst, class(header.kind))
        else {
            return;
        };
        let to = st
            .router
            .client_at(header.dst)
            .and_then(|c| Self::conn_of(st, c));
        if let Some(g) = to {
            send_at(&g.conn, header.encode(payload), due, &g.oversize);
        }
    }

    /// A probe from the host seat to a guest, impaired here (the origin) as its GGPO would be.
    fn send_probe(&self, st: &mut HostState, dst: u8, probe: Probe) {
        let Some(gen) = st.router.gen(HOST_SEAT) else {
            return;
        };
        let Some(due) = st.shaper.probe(HOST_SEAT, dst) else {
            return;
        };
        let to = st.router.client_at(dst).and_then(|c| Self::conn_of(st, c));
        if let Some(g) = to {
            let bytes = probe_datagram(HOST_SEAT, dst, gen, probe);
            send_at(&g.conn, bytes, due, &g.oversize);
        }
    }

    /// Every `PROBE_EVERY`: a ping to every guest, once the host's own xlive is seated (its
    /// generation names the probes, as it names its GGPO).
    fn probe_tick(self: &Arc<Self>) {
        let mut st = self.lock();
        let stamp = st.rtts.stamp(Instant::now());
        let guests: Vec<u8> = st
            .router
            .members()
            .into_iter()
            .map(|(s, ..)| s)
            .filter(|&s| s != HOST_SEAT)
            .collect();
        for seat in guests {
            self.send_probe(&mut st, seat, Probe::Ping(stamp));
        }
    }

    /// Every second: each guest's hop rtt, and the MEMBER frames it moves; then the round
    /// trips probed to each guest: the I5 RTT lines, and in the router for the host's xlive's
    /// view of that guest and the guest's view of the host (a guest bridge from before DELAY
    /// measures none of its own).
    fn measure(self: &Arc<Self>) {
        let mut st = self.lock();
        let hops: Vec<(ClientId, u16)> = st
            .conns
            .values()
            .filter_map(|g| Some((g.client?, quic_link::rtt_ms(&g.conn)?)))
            .collect();
        let outs = st.router.update_rtts(&hops);
        self.apply(&mut st, outs);
        let measured = st.rtts.all(Instant::now());
        let mut pairs = Vec::new();
        for &(seat, ms) in &measured {
            let Some(guest) = st.router.client_at(seat) else {
                continue;
            };
            emit(&probe::line(seat, ms));
            if let Some(own) = st.own {
                pairs.push((own, seat, ms));
            }
            pairs.push((guest, HOST_SEAT, ms));
        }
        let outs = st.router.update_pair_rtts(&pairs);
        self.apply(&mut st, outs);
    }
}

/// Whether a stdout line is a SEAT for another seat than the host's.
fn is_other_seat(line: &str) -> bool {
    line.strip_prefix("SEAT ")
        .and_then(|rest| rest.split(' ').next())
        .is_some_and(|seat| seat.parse() != Ok(HOST_SEAT))
}

impl LocalSink for Host {
    fn linked(self: Arc<Self>, link: LinkId) {
        let mut st = self.lock();
        st.own = Some(link);
        st.router.own_link(link);
    }

    fn frame(self: Arc<Self>, link: LinkId, frame: Frame) {
        let mut st = self.lock();
        if st.own != Some(link) {
            return;
        }
        let outs = st.router.frame(link, frame);
        self.apply(&mut st, outs);
    }

    fn unlinked(self: Arc<Self>, link: LinkId) {
        let mut st = self.lock();
        let outs = st.router.leave(link);
        self.apply(&mut st, outs);
        if st.own == Some(link) {
            st.own = None;
        }
    }

    fn datagram(self: Arc<Self>, from: SocketAddr, header: DatagramHeader, payload: &[u8]) {
        let mut st = self.lock();
        let Some(seat) = st.own.and_then(|l| st.router.seat_of(l)) else {
            return;
        };
        let Some(kind) = net_kind(header.kind) else {
            if header.seat == seat {
                self.local.register(from, seat);
            }
            return;
        };
        if !self.local.is_xlive(from) {
            return;
        }
        let gen = st.router.gen(seat).unwrap_or(0);
        for dst in st.router.datagram_targets(seat, header.seat) {
            let h = NetDatagram {
                kind,
                src: seat,
                dst,
                src_gen: gen,
                src_port: header.src_port,
                dst_port: header.dst_port,
            };
            self.send_own(&mut st, h, payload);
        }
    }

    fn ggpo(self: Arc<Self>, to: u8, payload: &[u8]) {
        let mut st = self.lock();
        let Some(gen) = st.router.gen(HOST_SEAT) else {
            return;
        };
        let h = NetDatagram {
            kind: NetKind::Ggpo,
            src: HOST_SEAT,
            dst: to,
            src_gen: gen,
            src_port: 0,
            dst_port: 0,
        };
        self.send_own(&mut st, h, payload);
    }
}

pub(super) async fn host(args: NetArgs) -> Result<(), Box<dyn Error>> {
    let (local, tcp) = Local::bind(args.link, args.base).await?;
    let endpoint = quic_link::endpoint(args.local).await?;
    let host = Arc::new(Host {
        st: Mutex::new(HostState {
            router: Router::for_host(SeatTable::random(), HOST_SEAT),
            shaper: Shaper::new(args.impair.clone(), args.seed, log),
            own: None,
            conns: HashMap::new(),
            controls: HashMap::new(),
            streams: HashMap::new(),
            queues: HashMap::new(),
            next_key: 0,
            public: None,
            rtts: Rtts::default(),
        }),
        local: local.clone(),
        next_client: AtomicU64::new(GUEST_CLIENTS),
    });

    local.start(tcp, host.clone());
    emit(&format!("LINK {}", local.port));
    emit(&format!(
        "TICKET {}",
        quic_link::ticket(&endpoint, args.local)
    ));
    let code = Arc::new(OnceLock::new());
    if !args.local {
        tokio::spawn(short_code(endpoint.clone(), code.clone()));
    }

    let accept = endpoint.clone();
    let h = host.clone();
    tokio::spawn(async move {
        while let Some(incoming) = accept.accept().await {
            let h = h.clone();
            tokio::spawn(async move {
                match incoming.await {
                    Ok(conn) => h.guest(conn).await,
                    Err(e) => log(&format!("guest connection: {e}")),
                }
            });
        }
    });
    spawn_probes(host.clone(), Host::probe_tick, Host::measure);

    let lister = Lister::new(host.clone(), code, (!args.local).then(|| endpoint.clone()));
    control_loop(|line| host_command(&host, line), lister).await;

    let conns: Vec<Connection> = host.lock().conns.values().map(|g| g.conn.clone()).collect();
    for conn in conns {
        conn.close(VarInt::from_u32(CLOSE_LEFT), b"host left");
    }
    let stats = host.lock().shaper.stats.line();
    finish(&endpoint, &stats).await
}

fn host_command(host: &Arc<Host>, line: &str) {
    let mut st = host.lock();
    // I5: the taken listing command is acknowledged on stdout (`PUBLIC <about>` / `PRIVATE`), so a room that never
    // lists shows in the sidecar's log where it stopped (the command, or the announce: LISTED/UNLISTED).
    if let Some(about) = line.strip_prefix("!public ") {
        st.public = Some(about.to_owned());
        emit(&format!("PUBLIC {about}"));
    } else if line == "!private" {
        st.public = None;
        emit("PRIVATE");
    } else {
        impair_command(&mut st.shaper, line);
    }
}

/// Host: a random short code for the ticket, stored again every RENEW while it hosts, each time
/// with the endpoint's direct addresses as they are then (a ticket like the one printed). A store
/// that fails is tried again (`short::host_code`), so a busy service still gives the room its code.
/// The ticket's interface snapshot blocks for some 15-20 ms (GetAdaptersAddresses on DEV), so it
/// moves this worker's other tasks off first.
async fn short_code(endpoint: Endpoint, slot: Arc<OnceLock<String>>) {
    let ticket = || tokio::task::block_in_place(|| quic_link::ticket(&endpoint, false));
    short::host_code(ticket, slot, emit, log).await
}

/// The host's short code and its public listing.
struct Lister {
    host: Arc<Host>,
    code: Arc<OnceLock<String>>,
    token: String,
    listed: Option<usize>,
    posted: Instant,
    /// Its home relay (`quic_link::home_relay`); None with `--local`. `relay` is the one last logged.
    endpoint: Option<Endpoint>,
    relay: Option<Option<String>>,
}

impl Lister {
    fn new(host: Arc<Host>, code: Arc<OnceLock<String>>, endpoint: Option<Endpoint>) -> Self {
        Self {
            host,
            code,
            token: format!("{:032x}", rand::random::<u128>()),
            listed: None,
            posted: Instant::now(),
            endpoint,
            relay: None,
        }
    }

    /// Whether the room has a home relay now, logged at the first look and on every change (`home relay: <url>|none`).
    fn reachable(&mut self) -> bool {
        let Some(endpoint) = &self.endpoint else {
            return false;
        };
        let relay = quic_link::home_relay(endpoint);
        if self.relay.as_ref() != Some(&relay) {
            log(&format!("home relay: {}", relay.as_deref().unwrap_or("none")));
            self.relay = Some(relay.clone());
        }
        relay.is_some()
    }
}

/// What the room is listed with now: its `!public` words while it is public, has an open seat under the list's
/// capacity and a home relay (B165: a host without one is unreachable for every guest off its LAN, and a list entry
/// for it only sends them into 50 s of dials); None takes it off the list.
fn listing(public: Option<String>, players: usize, relay: bool) -> Option<String> {
    public.filter(|_| players < rooms::LISTED_CAPACITY && relay)
}

impl Ticker for Lister {
    /// Lists the room while it is public and has an open seat, refreshed every REFRESH and on
    /// a change of player count; takes it off otherwise.
    async fn tick(&mut self) {
        let relay = self.reachable();
        let Some(code) = self.code.get() else {
            return;
        };
        let (public, players) = {
            let st = self.host.lock();
            (st.public.clone(), st.router.member_count())
        };
        // Announced with the capacity the deployed list service accepts (rooms::LISTED_CAPACITY), not the
        // native room's MAX_MEMBERS: the service refused every announce of 6 with a 400 that post_room did
        // not report, so no native room was ever listed. A room with no seat under that cap is unlisted,
        // as it was under MAX_MEMBERS.
        match listing(public, players, relay) {
            Some(about)
                if self.listed != Some(players) || self.posted.elapsed() >= rooms::REFRESH =>
            {
                let ok = rooms::post_room(code, &self.token, &about, players, rooms::LISTED_CAPACITY).await;
                let was = self.listed.is_some();
                self.listed = ok.then_some(players);
                self.posted = Instant::now();
                // I5: `LISTED <players>/<capacity>` once the service has the room, `UNLISTED` when it stops taking it.
                if ok && !was {
                    emit(&format!("LISTED {players}/{}", rooms::LISTED_CAPACITY));
                } else if !ok && was {
                    emit("UNLISTED");
                }
            }
            None if self.listed.is_some() => {
                rooms::delete(code, &self.token).await;
                self.listed = None;
                emit("UNLISTED");
            }
            _ => {}
        }
    }

    async fn end(&mut self) {
        if let (Some(code), Some(_)) = (self.code.get(), self.listed) {
            rooms::delete(code, &self.token).await;
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn listed_only_public_with_a_seat_and_a_home_relay() {
        let about = || Some("4-0badf00d Akira".to_owned());
        assert_eq!(listing(about(), 1, true), about());
        assert_eq!(listing(about(), 1, false), None, "no home relay: no guest off its LAN can reach it");
        assert_eq!(listing(about(), rooms::LISTED_CAPACITY, true), None, "full");
        assert_eq!(listing(None, 1, true), None, "private");
    }
}
