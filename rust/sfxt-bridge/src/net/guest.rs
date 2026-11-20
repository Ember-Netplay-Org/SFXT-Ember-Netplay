//! The guest bridge (see `net.rs`): its xlive's control frames pass through to the host, its
//! TCP_* frames become streams on the one hop, and its datagrams go out one per destination.
use super::*;
use crate::route::{printable, RTT_RESEND_MS};

struct GuestState {
    shaper: Shaper,
    /// The xlive link served now.
    link: Option<LinkId>,
    /// The control stream's writer, from the xlive's HELLO until its link ends.
    control: Option<mpsc::UnboundedSender<Write>>,
    /// This guest's seat and generation, from SEAT.
    me: Option<(u8, u8)>,
    /// The other members, as the last MEMBER said them.
    members: BTreeMap<u8, Member>,
    /// Virtual TCP by the xlive's connection id.
    streams: HashMap<u32, GuestStream>,
    /// Stream operations to each destination seat.
    queues: HashMap<u8, Ordered<(Ops, StreamOp)>>,
    next_key: u64,
    /// Set when this bridge leaves or its host is gone: the end is under way.
    ending: bool,
    /// The round trips from this guest's seat to each other member, probed end to end.
    rtts: Rtts,
    /// The measured rtt this bridge last gave its xlive per member seat (MEMBER), to resend
    /// on a move and to hold while the window has none; None until that member of this
    /// generation has been measured.
    told: [Option<u16>; MAX_MEMBERS],
}

/// A virtual TCP connection of this guest's xlive.
struct GuestStream {
    entry: StreamEntry,
    /// The member at the far end.
    peer: u8,
    /// The xlive dialled it and the far end has not answered yet.
    waiting: bool,
}

struct Guest {
    st: Mutex<GuestState>,
    local: Arc<Local>,
    conn: Connection,
    endpoint: Endpoint,
    oversize: Arc<AtomicBool>,
}

impl Guest {
    fn lock(&self) -> MutexGuard<'_, GuestState> {
        lock(&self.st)
    }

    fn to_xlive(&self, st: &GuestState, frame: &Frame) {
        if let Some(link) = st.link {
            self.local.send(link, frame);
        }
    }

    fn to_host(st: &GuestState, frame: &Frame) {
        match (frame.encode(Direction::ToBridge), &st.control) {
            (Ok(bytes), Some(writer)) => {
                let _ = writer.send(Write::Bytes(bytes));
            }
            (Err(e), _) => log(&format!(
                "frame 0x{:02x} to the host: {e}",
                frame.type_byte()
            )),
            _ => {}
        }
    }

    fn up(st: &GuestState, seat: u8) -> Option<&Member> {
        st.members.get(&seat).filter(|m| m.up)
    }

    /// The xlive's link ended: its seat in the room goes (BYE), and everything it held.
    fn end_session(&self, st: &mut GuestState) {
        if let Some(writer) = st.control.take() {
            if let Ok(bytes) = Frame::Bye.encode(Direction::ToBridge) {
                let _ = writer.send(Write::Bytes(bytes));
            }
            let _ = writer.send(Write::Close);
        }
        st.link = None;
        st.me = None;
        st.members.clear();
        st.streams.clear();
        st.queues.clear();
        st.rtts.clear();
        st.told = [None; MAX_MEMBERS];
        self.local.unbind_all_ggpo();
    }

    /// The xlive's HELLO: a control stream to the host, HELLO first.
    fn start_session(self: &Arc<Self>, st: &mut GuestState, hello: Frame) {
        let (writer, rx) = mpsc::unbounded_channel();
        st.control = Some(writer.clone());
        Self::to_host(st, &hello);
        let guest = self.clone();
        tokio::spawn(async move {
            let (send, recv) = match guest.conn.open_bi().await {
                Ok(streams) => streams,
                Err(e) => return log(&format!("control stream: {e}")),
            };
            tokio::spawn(write_loop(send, rx));
            let mut reader = FrameReader::new(recv, Direction::ToXlive);
            while let Ok(Some(frame)) = reader.next().await {
                guest.host_frame(&writer, frame);
            }
            // A lost connection ends the stream too: `host_gone` tells the xlive about that.
            if guest.conn.close_reason().is_some() {
                return;
            }
            // The host ended this control stream (a DENY, a protocol error): the xlive's link
            // goes with it, unless it is already gone.
            let mut st = guest.lock();
            if st.control.as_ref().is_some_and(|w| w.same_channel(&writer)) && !st.ending {
                if let Some(link) = st.link {
                    guest.local.close(link);
                }
                guest.end_session(&mut st);
            }
        });
    }

    /// A control frame from the host, for the session of `writer`.
    fn host_frame(self: &Arc<Self>, writer: &mpsc::UnboundedSender<Write>, mut frame: Frame) {
        let mut st = self.lock();
        if !st.control.as_ref().is_some_and(|w| w.same_channel(writer)) {
            return;
        }
        // A member up, as the host tells it, with the round trip this guest measured to it in
        // place of the host's hop sum. Once measured, the last measure holds while the window
        // has none (before the next pong, or every pair lost under heavy loss), as the
        // router's pairs do on the host: the hop sum (about 1 ms on a LAN) never comes back
        // for that member. So during a probe outage the xlive keeps hearing the held value.
        if let Frame::Member(m) = &mut frame {
            let me = st.me.map(|me| me.0);
            if usize::from(m.seat) < MAX_MEMBERS && Some(m.seat) != me {
                let seat = usize::from(m.seat);
                let changed = st
                    .members
                    .get(&m.seat)
                    .is_none_or(|p| !p.up || p.gen != m.gen);
                if !m.up || changed {
                    // Gone, or a new member at that seat: what was measured was someone else's.
                    st.rtts.forget(m.seat);
                    st.told[seat] = None;
                }
                if m.up {
                    if let Some(ms) = st.rtts.rtt(m.seat, Instant::now()) {
                        st.told[seat] = Some(ms);
                    }
                    if let Some(ms) = st.told[seat] {
                        m.rtt_ms = ms;
                    }
                }
            }
        }
        match &frame {
            Frame::Seat(s) => {
                st.me = Some((s.seat, s.gen));
                emit(&format!("SEAT {} {}", s.seat, s.gen));
            }
            Frame::Member(m)
                if usize::from(m.seat) < MAX_MEMBERS && Some(m.seat) != st.me.map(|me| me.0) =>
            {
                let was = Self::up(&st, m.seat).map(|p| p.gen);
                if m.up && was != Some(m.gen) {
                    emit(&format!("MEMBER {} up {}", m.seat, printable(&m.name)));
                    self.local.bind_ggpo(m.seat);
                } else if !m.up && was.is_some() {
                    emit(&format!("MEMBER {} down", m.seat));
                    self.local.unbind_ggpo(m.seat);
                    self.end_streams(&mut st, Some(m.seat));
                }
                st.members.insert(m.seat, m.clone());
            }
            Frame::Deny(reason) => {
                if *reason == DenyReason::Full {
                    emit("FULL");
                }
                self.to_xlive(&st, &frame);
                if let Some(link) = st.link {
                    self.local.close(link);
                }
                st.ending = true;
                let stats = st.shaper.stats.line();
                let (endpoint, conn) = (self.endpoint.clone(), self.conn.clone());
                tokio::spawn(async move {
                    conn.close(VarInt::from_u32(CLOSE_LEFT), b"denied");
                    let _ = finish(&endpoint, &stats).await;
                });
                return;
            }
            _ => {}
        }
        self.to_xlive(&st, &frame);
    }

    /// The connection to the host ended without this bridge leaving: tell everyone, then go.
    async fn host_gone(self: Arc<Self>) {
        let reason = self.conn.closed().await;
        let stats = {
            let mut st = self.lock();
            if st.ending {
                return;
            }
            st.ending = true;
            log(&format!("the host is gone: {reason}"));
            // Seat 0 is the host's whether its xlive was up or not; the rest were reached
            // through it.
            emit(&format!("MEMBER {HOST_SEAT} down"));
            self.end_streams(&mut st, None);
            let up: Vec<Member> = st.members.values().filter(|m| m.up).cloned().collect();
            for m in up {
                if m.seat != HOST_SEAT {
                    emit(&format!("MEMBER {} down", m.seat));
                }
                let down = Member {
                    up: false,
                    rtt_ms: RTT_UNKNOWN,
                    ..m
                };
                self.to_xlive(&st, &Frame::Member(down));
            }
            if let Some(link) = st.link {
                self.local.close(link);
            }
            st.control = None;
            st.shaper.stats.line()
        };
        tokio::time::sleep(HOST_GONE_EXIT).await;
        let _ = finish(&self.endpoint, &stats).await;
    }

    /// The xlive's TCP_OPEN: a stream to the host with the open header.
    fn open(self: &Arc<Self>, st: &mut GuestState, open: TcpOpen) {
        let refuse =
            |st: &GuestState| self.to_xlive(st, &Frame::Tcp(TcpSignal::Refused, open.conn));
        let (Some((seat, gen)), Some(peer)) = (st.me, Self::up(st, open.dst_seat)) else {
            return refuse(st);
        };
        if open.conn & BRIDGE_CONN_BIT != 0
            || st.streams.contains_key(&open.conn)
            || open.dst_seat == seat
        {
            return refuse(st);
        }
        let header = StreamOpen {
            src: seat,
            dst: open.dst_seat,
            src_gen: gen,
            dst_gen: peer.gen,
            src_port: open.src_port,
            dst_port: open.dst_port,
            conn: open.conn,
        };
        let (ops, rx) = mpsc::unbounded_channel();
        let key = st.next_key;
        st.next_key += 1;
        st.streams.insert(
            open.conn,
            GuestStream {
                entry: StreamEntry { key, ops },
                peer: open.dst_seat,
                waiting: true,
            },
        );
        let guest = self.clone();
        let on: Arc<dyn Fn(StreamEvent) + Send + Sync> =
            Arc::new(move |e| guest.stream_event(open.conn, key, e));
        let guest = self.clone();
        let conn = self.conn.clone();
        open_stream(conn, header, rx, on, move || {
            guest.stream_done(open.conn, key)
        });
    }

    /// A stream the host opened to this guest: the xlive's TCP_INCOMING.
    async fn incoming(self: Arc<Self>, send: SendStream, mut recv: RecvStream) {
        let mut first = [0u8; 2];
        if recv.read_exact(&mut first).await.is_err() {
            return;
        }
        let Some(h) = open_header(first, &mut recv).await else {
            return refuse_stream(send);
        };
        let (ops, rx) = mpsc::unbounded_channel();
        let key = {
            let mut st = self.lock();
            let ok = st.me == Some((h.dst, h.dst_gen))
                && st.link.is_some()
                && h.conn & BRIDGE_CONN_BIT != 0
                && !st.streams.contains_key(&h.conn);
            if !ok {
                return refuse_stream(send);
            }
            let key = st.next_key;
            st.next_key += 1;
            st.streams.insert(
                h.conn,
                GuestStream {
                    entry: StreamEntry { key, ops },
                    peer: h.src,
                    waiting: false,
                },
            );
            let incoming = TcpIncoming {
                conn: h.conn,
                src_seat: h.src,
                src_gen: h.src_gen,
                src_port: h.src_port,
                dst_port: h.dst_port,
            };
            self.to_xlive(&st, &Frame::TcpIncoming(incoming));
            key
        };
        let guest = self.clone();
        let on: Arc<dyn Fn(StreamEvent) + Send + Sync> =
            Arc::new(move |e| guest.stream_event(h.conn, key, e));
        let guest = self.clone();
        spawn_stream(send, recv, Role::Acceptor, rx, on, move || {
            guest.stream_done(h.conn, key)
        });
    }

    fn stream_event(&self, conn: u32, key: u64, event: StreamEvent) {
        let mut st = self.lock();
        let Some(stream) = st.streams.get_mut(&conn).filter(|s| s.entry.key == key) else {
            return;
        };
        stream.waiting = false;
        let (frame, ends) = event_frame(conn, event);
        if ends {
            st.streams.remove(&conn);
        }
        self.to_xlive(&st, &frame);
    }

    fn stream_done(&self, conn: u32, key: u64) {
        let mut st = self.lock();
        if st.streams.get(&conn).is_some_and(|s| s.entry.key == key) {
            st.streams.remove(&conn);
        }
    }

    /// Ends the xlive's connections with a member that is gone (every member: None) before
    /// it hears MEMBER down, the order the router keeps on one link: REFUSED to a dial still
    /// waiting for its answer, RESET otherwise. Their streams are reset as they drop.
    fn end_streams(&self, st: &mut GuestState, peer: Option<u8>) {
        let gone = |s: &GuestStream| peer.is_none_or(|p| p == s.peer);
        let mut ended: Vec<(u32, bool)> = st
            .streams
            .iter()
            .filter(|(_, s)| gone(s))
            .map(|(&conn, s)| (conn, s.waiting))
            .collect();
        ended.sort_unstable();
        st.streams.retain(|_, s| !gone(s));
        st.queues.retain(|&p, _| peer.is_some_and(|gone| gone != p));
        for (conn, waiting) in ended {
            let signal = if waiting {
                TcpSignal::Refused
            } else {
                TcpSignal::Reset
            };
            self.to_xlive(st, &Frame::Tcp(signal, conn));
        }
    }

    /// A TCP frame from the xlive for one of its streams, impaired here (the origin).
    fn stream_frame(&self, st: &mut GuestState, frame: Frame) {
        let Some((conn, op, ends)) = frame_op(frame).ok() else {
            return;
        };
        let (Some(stream), Some((seat, _))) = (st.streams.get(&conn), st.me) else {
            if matches!(op, StreamOp::Data(_)) {
                self.to_xlive(st, &Frame::Tcp(TcpSignal::Reset, conn));
            }
            return;
        };
        let (ops, peer) = (stream.entry.ops.clone(), stream.peer);
        if ends {
            st.streams.remove(&conn);
        }
        let GuestState { shaper, queues, .. } = st;
        shaper.stream_item(queues, peer, (seat, peer), (ops, op), || send_op);
    }

    /// A datagram from the host for this guest's xlive or sidecar.
    fn datagram_in(&self, bytes: &Bytes) {
        let Some((h, payload)) = NetDatagram::parse(bytes) else {
            return;
        };
        let mut st = self.lock();
        let from_member = Self::up(&st, h.src).is_some_and(|m| m.gen == h.src_gen);
        if st.me.map(|me| me.0) != Some(h.dst) || !from_member {
            return;
        }
        if h.kind == NetKind::Probe {
            if let Some(stamp) = st.rtts.on_probe(h.src, payload, Instant::now()) {
                self.send_probe(&mut st, h.src, Probe::Pong(stamp));
            }
            return;
        }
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
    }

    /// A probe from this guest's seat to a member, impaired here as its GGPO would be (the
    /// host relays one for another guest unimpaired, as it relays GGPO).
    fn send_probe(&self, st: &mut GuestState, dst: u8, probe: Probe) {
        let Some((seat, gen)) = st.me else {
            return;
        };
        if let Some(due) = st.shaper.probe(seat, dst) {
            send_at(
                &self.conn,
                probe_datagram(seat, dst, gen, probe),
                due,
                &self.oversize,
            );
        }
    }

    /// Every `PROBE_EVERY`: a ping to every other member that is up.
    fn probe_tick(self: &Arc<Self>) {
        let mut st = self.lock();
        let Some((seat, _)) = st.me.filter(|_| !st.ending) else {
            return;
        };
        let stamp = st.rtts.stamp(Instant::now());
        let others: Vec<u8> = st
            .members
            .values()
            .filter(|m| m.up && m.seat != seat)
            .map(|m| m.seat)
            .collect();
        for dst in others {
            self.send_probe(&mut st, dst, Probe::Ping(stamp));
        }
    }

    /// Every second: the I5 RTT line for every member measured, and a MEMBER to the xlive
    /// for each whose round trip moved by `RTT_RESEND_MS` or more since it was told.
    fn report(self: &Arc<Self>) {
        let mut st = self.lock();
        if st.ending || st.me.is_none() {
            return;
        }
        for (seat, ms) in st.rtts.all(Instant::now()) {
            let Some(m) = Self::up(&st, seat).cloned() else {
                continue;
            };
            emit(&probe::line(seat, ms));
            let told = &mut st.told[usize::from(seat)];
            if told.is_some_and(|t| t.abs_diff(ms) < RTT_RESEND_MS) {
                continue;
            }
            *told = Some(ms);
            let m = Member { rtt_ms: ms, ..m };
            st.members.insert(seat, m.clone());
            self.to_xlive(&st, &Frame::Member(m));
        }
    }

    /// A datagram from this guest's xlive or sidecar to one seat, impaired here.
    fn send(&self, st: &mut GuestState, header: NetDatagram, payload: &[u8]) {
        if let Some(due) = st
            .shaper
            .datagram(header.src, header.dst, class(header.kind))
        {
            send_at(&self.conn, header.encode(payload), due, &self.oversize);
        }
    }
}

impl LocalSink for Guest {
    fn linked(self: Arc<Self>, link: LinkId) {
        self.lock().link = Some(link);
    }

    fn frame(self: Arc<Self>, link: LinkId, frame: Frame) {
        let mut st = self.lock();
        if st.link != Some(link) || st.ending {
            return;
        }
        match frame {
            Frame::Hello(_) if st.control.is_none() => self.start_session(&mut st, frame),
            Frame::SessionPut(_) | Frame::SessionDel { .. } | Frame::Line { .. }
                if st.control.is_some() =>
            {
                Self::to_host(&st, &frame)
            }
            Frame::TcpOpen(open) => self.open(&mut st, open),
            Frame::Tcp(..) | Frame::TcpData { .. } => self.stream_frame(&mut st, frame),
            Frame::Bye => {
                self.local.close(link);
                self.end_session(&mut st);
            }
            other => {
                log(&format!(
                    "xlive: frame 0x{:02x} out of turn: link closed",
                    other.type_byte()
                ));
                self.local.close(link);
                self.end_session(&mut st);
            }
        }
    }

    fn unlinked(self: Arc<Self>, link: LinkId) {
        let mut st = self.lock();
        if st.link == Some(link) {
            self.end_session(&mut st);
        }
    }

    fn datagram(self: Arc<Self>, from: SocketAddr, header: DatagramHeader, payload: &[u8]) {
        let mut st = self.lock();
        let Some((seat, gen)) = st.me else {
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
        let targets: Vec<u8> = st
            .members
            .values()
            .filter(|m| {
                m.up && m.seat != seat && (header.seat == ALL_OTHERS || header.seat == m.seat)
            })
            .map(|m| m.seat)
            .collect();
        for dst in targets {
            let h = NetDatagram {
                kind,
                src: seat,
                dst,
                src_gen: gen,
                src_port: header.src_port,
                dst_port: header.dst_port,
            };
            self.send(&mut st, h, payload);
        }
    }

    fn ggpo(self: Arc<Self>, to: u8, payload: &[u8]) {
        let mut st = self.lock();
        let Some((seat, gen)) = st.me else {
            return;
        };
        let h = NetDatagram {
            kind: NetKind::Ggpo,
            src: seat,
            dst: to,
            src_gen: gen,
            src_port: 0,
            dst_port: 0,
        };
        self.send(&mut st, h, payload);
    }
}

/// A ticket as given, or the ticket a short code stands for (`CODE-ERROR` when it fails).
async fn resolve(target: &str) -> Result<iroh::EndpointAddr, Box<dyn Error>> {
    if let Some(addr) = quic_link::parse_ticket(target) {
        return Ok(addr);
    }
    let ticket = short::resolve_target(target, emit, log).await?;

    log(&format!("code resolves to {ticket}"));
    quic_link::parse_ticket(&ticket).ok_or_else(|| "the code's ticket is not a node id".into())
}

pub(super) async fn join(args: NetArgs) -> Result<(), Box<dyn Error>> {
    let target = resolve(args.target.as_deref().unwrap_or_default()).await?;
    log(&format!(
        "dialing {} at {} direct address(es) from the ticket, and by address lookup",
        target.id.fmt_short(),
        target.ip_addrs().count()
    ));
    let endpoint = quic_link::endpoint(args.local).await?;
    // A dial right after the host made its room can find nothing yet (its address lookup record
    // is not out, its relay not known) and times out; the next one gets through. So dial again
    // until CONNECT_TIMEOUT is spent, which stays inside the sidecar's seat wait (LobbyFlow kSeatMs).
    let deadline = tokio::time::Instant::now() + CONNECT_TIMEOUT;
    let mut attempt = 0;
    let conn = loop {
        attempt += 1;
        let left = deadline.saturating_duration_since(tokio::time::Instant::now());
        let why = match tokio::time::timeout(left.min(CONNECT_ATTEMPT), endpoint.connect(target.clone(), quic_link::ALPN)).await {
            Ok(Ok(conn)) => break conn,
            Ok(Err(error)) => format!("{error:#}"),
            Err(_) => format!("no answer in {} s", left.min(CONNECT_ATTEMPT).as_secs()),
        };
        if tokio::time::Instant::now() + Duration::from_secs(2) >= deadline {
            log(&format!("dial {attempt}: {why}"));
            // I5: why this join ends, for the sidecar (a closed room or an offline host look the same from here).
            emit(JOIN_UNREACHABLE);
            return Err("the host did not answer".into());
        }
        log(&format!("dial {attempt}: {why}; again"));
        tokio::time::sleep(Duration::from_secs(1)).await;
    };
    log(&format!("connected: {}", quic_link::describe(&conn)));
    quic_link::watch_paths(conn.clone(), "the host".to_owned(), log);
    let (local, tcp) = Local::bind(args.link, args.base).await?;
    let guest = Arc::new(Guest {
        st: Mutex::new(GuestState {
            shaper: Shaper::new(args.impair.clone(), args.seed, log),
            link: None,
            control: None,
            me: None,
            members: BTreeMap::new(),
            streams: HashMap::new(),
            queues: HashMap::new(),
            next_key: 0,
            ending: false,
            rtts: Rtts::default(),
            told: [None; MAX_MEMBERS],
        }),
        local: local.clone(),
        conn: conn.clone(),
        endpoint: endpoint.clone(),
        oversize: Arc::new(AtomicBool::new(false)),
    });

    let g = guest.clone();
    quic_link::receive_datagrams(conn.clone(), Arc::new(move |b| g.datagram_in(&b)));
    let g = guest.clone();
    tokio::spawn(async move {
        while let Ok((send, recv)) = g.conn.accept_bi().await {
            tokio::spawn(g.clone().incoming(send, recv));
        }
    });
    tokio::spawn(guest.clone().host_gone());
    spawn_probes(guest.clone(), Guest::probe_tick, Guest::report);
    local.start(tcp, guest.clone());
    emit(&format!("LINK {}", local.port));

    control_loop(|line| impair_command(&mut guest.lock().shaper, line), ()).await;

    let leaving = {
        let mut st = guest.lock();
        // Already ending: the host is gone or this guest was denied, and that path exits.
        let leaving = !st.ending;
        st.ending = true;
        if leaving {
            guest.end_session(&mut st);
        }
        leaving.then(|| st.shaper.stats.line())
    };
    let Some(stats) = leaving else {
        return std::future::pending().await;
    };
    conn.close(VarInt::from_u32(CLOSE_LEFT), b"left");
    finish(&endpoint, &stats).await
}
