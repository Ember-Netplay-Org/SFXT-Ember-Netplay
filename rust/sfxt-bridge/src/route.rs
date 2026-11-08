//! The room's switch, as pure state (no sockets, no clock): the member table, the session
//! store per (seat, xnkid), datagram routing (unicast and 0xFF fan-out), the virtual TCP
//! connection table, LINE fan-out, and the DENY rules (version, duplicate XUID, a seventh
//! member). The hub (and later the bridge host) feeds it the frames each link reads and
//! carries out the `Out`s it returns, in order.
//!
//! Choices the spec leaves open, fixed here:
//! - HELLO checks run in the order version, duplicate XUID, full.
//! - On SEAT the new member gets, in order: SEAT, MEMBER for every member in seat order (itself
//!   included), then every stored SESSION. Every other member then gets its MEMBER up.
//! - On a leave, in order: its connections end (REFUSED to a dialler still waiting, RESET
//!   otherwise), its sessions go (SESSION_DEL to every member left), then MEMBER down.
//! - Virtual TCP: data and a FIN the dialler sends before the far end accepts wait here (at
//!   most `MAX_PENDING` bytes, then both ends are reset) and follow the ACCEPTED. A frame for a
//!   connection the hub does not know is answered with RESET when it is data, else ignored.
//! - A LINE or datagram to the sender's own seat, or to a seat no one holds, is dropped.
//! - A protocol error (a frame before HELLO, a second HELLO, an OPEN with a bridge-side id or
//!   an id in use) ends that link like a BYE, except that an OPEN is only refused.
use std::collections::{BTreeMap, HashMap};
use std::net::SocketAddr;

use crate::link::{
    DenyReason, Frame, Hello, Member, SessionRecord, TcpIncoming, TcpOpen, TcpSignal, Xnkid,
    ALL_OTHERS, ANY_SEAT, BRIDGE_CONN_BIT, MAX_STRING, RTT_UNKNOWN, VERSION,
};
use crate::seat::{in_addr, SeatTable};

/// One link (a connected xlive), seated or not, numbered by the caller.
pub type ClientId = u64;

/// Dialler data held before the far end accepts.
pub const MAX_PENDING: usize = 1 << 20;
/// The rtt the hub reports: every member is on this PC's loopback.
pub const HUB_RTT_MS: u16 = 0;

/// A seated member as the far side of a stream.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct Origin {
    pub client: ClientId,
    pub seat: u8,
}

/// What the caller does, in this order.
#[derive(Clone, Debug, PartialEq, Eq)]
pub enum Out {
    /// A control frame to that link, now.
    Send { to: ClientId, frame: Frame },
    /// A virtual TCP frame from one member to another: kept in order per (from, to) and
    /// impaired as class tcp.
    Stream {
        from: Origin,
        to: Origin,
        frame: Frame,
    },
    /// End that link once what was sent to it is out.
    Close(ClientId),
    /// A stdout line (I5).
    Print(String),
    /// A stderr line.
    Log(String),
    /// A member was seated: bind its GGPO ports (I4).
    Joined { seat: u8, port_base: u16 },
    /// A member left: drop its GGPO ports and its datagram address.
    Left { client: ClientId, seat: u8 },
}

#[derive(Clone, Debug)]
struct Entry {
    client: ClientId,
    gen: u8,
    xuid: u64,
    name: String,
    port_base: u16,
    udp: Option<SocketAddr>,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
enum Side {
    Dialler = 0,
    Acceptor = 1,
}

impl Side {
    fn other(self) -> Self {
        match self {
            Self::Dialler => Self::Acceptor,
            Self::Acceptor => Self::Dialler,
        }
    }
}

#[derive(Clone, Copy, Debug)]
struct End {
    origin: Origin,
    /// The id this end's xlive uses for the connection.
    conn: u32,
}

#[derive(Debug)]
struct Conn {
    ends: [End; 2],
    open: bool,
    /// Dialler frames (data, FIN) for the acceptor, until it accepts.
    pending: Vec<Frame>,
    pending_bytes: usize,
    fin: [bool; 2],
}

impl Conn {
    fn end(&self, side: Side) -> End {
        self.ends[side as usize]
    }
}

pub struct Router {
    seats: SeatTable,
    members: BTreeMap<u8, Entry>,
    seat_of: HashMap<ClientId, u8>,
    sessions: BTreeMap<(u8, Xnkid), SessionRecord>,
    conns: HashMap<u64, Conn>,
    conn_ids: HashMap<(ClientId, u32), (u64, Side)>,
    next_key: u64,
    next_bridge_conn: u32,
}

/// What a stdout line may show of a name: one line, printable.
fn printable(name: &str) -> String {
    name.chars()
        .map(|c| if c.is_control() { '?' } else { c })
        .collect()
}

/// A name that fits a u8 length after the lossy UTF-8 decode, cut on a char boundary.
fn fit(mut name: String) -> String {
    if name.len() > MAX_STRING {
        let mut end = MAX_STRING;
        while !name.is_char_boundary(end) {
            end -= 1;
        }
        name.truncate(end);
    }
    name
}

impl Router {
    pub fn new(seats: SeatTable) -> Self {
        Self {
            seats,
            members: BTreeMap::new(),
            seat_of: HashMap::new(),
            sessions: BTreeMap::new(),
            conns: HashMap::new(),
            conn_ids: HashMap::new(),
            next_key: 0,
            next_bridge_conn: 0,
        }
    }

    pub fn seat_of(&self, client: ClientId) -> Option<u8> {
        self.seat_of.get(&client).copied()
    }

    /// (seat, client, port base) of every member, in seat order.
    pub fn members(&self) -> Vec<(u8, ClientId, u16)> {
        self.members
            .iter()
            .map(|(&s, m)| (s, m.client, m.port_base))
            .collect()
    }

    /// HELLO.portBase of the member at a seat.
    pub fn port_base(&self, seat: u8) -> Option<u16> {
        self.members.get(&seat).map(|m| m.port_base)
    }

    pub fn member_count(&self) -> usize {
        self.members.len()
    }

    /// Open virtual TCP connections (tests and leak checks).
    pub fn conn_count(&self) -> usize {
        self.conns.len()
    }

    pub fn session_count(&self) -> usize {
        self.sessions.len()
    }

    fn member_frame(&self, seat: u8, m: &Entry, up: bool) -> Frame {
        Frame::Member(Member {
            seat,
            gen: m.gen,
            up,
            ina: in_addr(seat, m.gen),
            xnaddr: self.seats.xnaddr(seat, m.gen),
            xuid: m.xuid,
            rtt_ms: if up { HUB_RTT_MS } else { RTT_UNKNOWN },
            name: m.name.clone(),
        })
    }

    fn origin(&self, seat: u8) -> Option<Origin> {
        self.members.get(&seat).map(|m| Origin {
            client: m.client,
            seat,
        })
    }

    /// One frame read from a link. The first one must be HELLO.
    pub fn frame(&mut self, client: ClientId, frame: Frame) -> Vec<Out> {
        let Some(seat) = self.seat_of(client) else {
            return match frame {
                Frame::Hello(hello) => self.hello(client, hello),
                other => vec![
                    Out::Log(format!(
                        "link {client}: frame 0x{:02x} before HELLO",
                        other.type_byte()
                    )),
                    Out::Close(client),
                ],
            };
        };
        let me = Origin { client, seat };
        match frame {
            Frame::TcpOpen(open) => self.open(me, open),
            Frame::Tcp(signal, conn) => self.signal(me, signal, conn),
            Frame::TcpData { conn, bytes } => self.data(me, conn, bytes),
            Frame::SessionPut(record) => self.put(seat, record),
            Frame::SessionDel { xnkid, .. } => self.del(seat, xnkid),
            Frame::Line { seat: dst, text } => self.line(seat, dst, text),
            Frame::Bye => {
                let mut outs = self.leave(client);
                outs.push(Out::Close(client));
                outs
            }
            other => {
                let mut outs = vec![Out::Log(format!(
                    "seat {seat}: unexpected frame 0x{:02x}",
                    other.type_byte()
                ))];
                outs.extend(self.leave(client));
                outs.push(Out::Close(client));
                outs
            }
        }
    }

    fn deny(client: ClientId, reason: DenyReason, why: String) -> Vec<Out> {
        vec![
            Out::Log(why),
            Out::Send {
                to: client,
                frame: Frame::Deny(reason),
            },
            Out::Close(client),
        ]
    }

    fn hello(&mut self, client: ClientId, hello: Hello) -> Vec<Out> {
        let name = fit(hello.name);
        let shown = printable(&name);
        if hello.version != VERSION {
            let why = format!("refused {shown}: link version {}", hello.version);
            return Self::deny(client, DenyReason::Version, why);
        }
        if self.members.values().any(|m| m.xuid == hello.xuid) {
            let why = format!("refused {shown}: xuid {:016x} is in the room", hello.xuid);
            return Self::deny(client, DenyReason::DuplicateXuid, why);
        }
        let requested = (hello.requested_seat != ANY_SEAT).then_some(hello.requested_seat);
        let Some((seat, gen)) = self.seats.assign(requested) else {
            return Self::deny(client, DenyReason::Full, format!("refused {shown}: full"));
        };
        let entry = Entry {
            client,
            gen,
            xuid: hello.xuid,
            name,
            port_base: hello.port_base,
            udp: None,
        };
        self.seat_of.insert(client, seat);
        self.members.insert(seat, entry.clone());

        let mut outs = vec![Out::Send {
            to: client,
            frame: Frame::Seat(crate::link::Seat {
                seat,
                gen,
                ina: in_addr(seat, gen),
                xnaddr: self.seats.xnaddr(seat, gen),
                room_nonce: *self.seats.nonce(),
            }),
        }];
        for (&s, m) in &self.members {
            outs.push(Out::Send {
                to: client,
                frame: self.member_frame(s, m, true),
            });
        }
        for (&(host_seat, _), record) in &self.sessions {
            outs.push(Out::Send {
                to: client,
                frame: Frame::Session {
                    host_seat,
                    record: record.clone(),
                },
            });
        }
        let up = self.member_frame(seat, &entry, true);
        for m in self.members.values().filter(|m| m.client != client) {
            outs.push(Out::Send {
                to: m.client,
                frame: up.clone(),
            });
        }
        if requested.is_some_and(|r| r != seat) {
            outs.push(Out::Log(format!(
                "{shown} asked for seat {}, which is taken or not a seat",
                hello.requested_seat
            )));
        }
        outs.push(Out::Print(format!("SEAT {seat} {gen}")));
        outs.push(Out::Print(format!("MEMBER {seat} up {shown}")));
        outs.push(Out::Joined {
            seat,
            port_base: hello.port_base,
        });
        outs
    }

    /// The link of a member ended (closed, broken, BYE): everything it held goes. Nothing for
    /// a link that was never seated.
    pub fn leave(&mut self, client: ClientId) -> Vec<Out> {
        let Some(seat) = self.seat_of.remove(&client) else {
            return Vec::new();
        };
        let entry = self
            .members
            .remove(&seat)
            .expect("a seated client is a member");
        self.seats.release(seat);
        let mut outs = Vec::new();

        let me = Origin { client, seat };
        let mut keys: Vec<u64> = self
            .conns
            .iter()
            .filter(|(_, c)| c.ends.iter().any(|e| e.origin.client == client))
            .map(|(&k, _)| k)
            .collect();
        keys.sort_unstable();
        for key in keys {
            let conn = self.remove_conn(key);
            for side in [Side::Dialler, Side::Acceptor] {
                let other = conn.end(side);
                if other.origin.client == client {
                    continue;
                }
                let signal = if !conn.open && side == Side::Dialler {
                    TcpSignal::Refused
                } else {
                    TcpSignal::Reset
                };
                outs.push(Out::Stream {
                    from: me,
                    to: other.origin,
                    frame: Frame::Tcp(signal, other.conn),
                });
            }
        }

        let gone: Vec<Xnkid> = self
            .sessions
            .range((seat, [0; 8])..=(seat, [0xFF; 8]))
            .map(|(&(_, kid), _)| kid)
            .collect();
        for xnkid in gone {
            self.sessions.remove(&(seat, xnkid));
            for m in self.members.values() {
                outs.push(Out::Send {
                    to: m.client,
                    frame: Frame::SessionDel {
                        host_seat: seat,
                        xnkid,
                    },
                });
            }
        }

        let down = self.member_frame(seat, &entry, false);
        for m in self.members.values() {
            outs.push(Out::Send {
                to: m.client,
                frame: down.clone(),
            });
        }
        outs.push(Out::Print(format!("MEMBER {seat} down")));
        outs.push(Out::Left { client, seat });
        outs
    }

    fn remove_conn(&mut self, key: u64) -> Conn {
        let conn = self.conns.remove(&key).expect("a listed connection");
        for end in conn.ends {
            self.conn_ids.remove(&(end.origin.client, end.conn));
        }
        conn
    }

    /// A bridge-side id (high bit set) not in use on that link.
    fn bridge_conn(&mut self, client: ClientId) -> u32 {
        loop {
            self.next_bridge_conn = self.next_bridge_conn.wrapping_add(1) & !BRIDGE_CONN_BIT;
            let id = BRIDGE_CONN_BIT | self.next_bridge_conn;
            if self.next_bridge_conn != 0 && !self.conn_ids.contains_key(&(client, id)) {
                return id;
            }
        }
    }

    fn open(&mut self, me: Origin, open: TcpOpen) -> Vec<Out> {
        let refuse = |why: String| {
            vec![
                Out::Log(why),
                Out::Send {
                    to: me.client,
                    frame: Frame::Tcp(TcpSignal::Refused, open.conn),
                },
            ]
        };
        if open.conn & BRIDGE_CONN_BIT != 0 || self.conn_ids.contains_key(&(me.client, open.conn)) {
            return refuse(format!(
                "seat {}: TCP_OPEN with id 0x{:08x}, bridge-side or in use",
                me.seat, open.conn
            ));
        }
        let Some(dst) = self.origin(open.dst_seat) else {
            // No member there: refused at once, as a connect to a dead host ends.
            return vec![Out::Send {
                to: me.client,
                frame: Frame::Tcp(TcpSignal::Refused, open.conn),
            }];
        };
        let gen = self.members[&me.seat].gen;
        let bid = self.bridge_conn(dst.client);
        let key = self.next_key;
        self.next_key += 1;
        self.conns.insert(
            key,
            Conn {
                ends: [
                    End {
                        origin: me,
                        conn: open.conn,
                    },
                    End {
                        origin: dst,
                        conn: bid,
                    },
                ],
                open: false,
                pending: Vec::new(),
                pending_bytes: 0,
                fin: [false; 2],
            },
        );
        self.conn_ids
            .insert((me.client, open.conn), (key, Side::Dialler));
        self.conn_ids
            .insert((dst.client, bid), (key, Side::Acceptor));
        vec![Out::Stream {
            from: me,
            to: dst,
            frame: Frame::TcpIncoming(TcpIncoming {
                conn: bid,
                src_seat: me.seat,
                src_gen: gen,
                src_port: open.src_port,
                dst_port: open.dst_port,
            }),
        }]
    }

    fn signal(&mut self, me: Origin, signal: TcpSignal, conn: u32) -> Vec<Out> {
        let Some(&(key, side)) = self.conn_ids.get(&(me.client, conn)) else {
            return Vec::new();
        };
        let c = self.conns.get_mut(&key).expect("an indexed connection");
        let other = c.end(side.other());
        let to_other = |frame| Out::Stream {
            from: me,
            to: other.origin,
            frame,
        };
        match signal {
            TcpSignal::Accepted | TcpSignal::Refused if side != Side::Acceptor || c.open => {
                Vec::new()
            }
            TcpSignal::Accepted => {
                c.open = true;
                c.pending_bytes = 0;
                let pending = std::mem::take(&mut c.pending);
                let both_fin = c.fin == [true; 2];
                let mut outs = vec![to_other(Frame::Tcp(TcpSignal::Accepted, other.conn))];
                outs.extend(pending.into_iter().map(|frame| Out::Stream {
                    from: other.origin,
                    to: me,
                    frame,
                }));
                if both_fin {
                    self.remove_conn(key);
                }
                outs
            }
            TcpSignal::Refused => {
                self.remove_conn(key);
                vec![to_other(Frame::Tcp(TcpSignal::Refused, other.conn))]
            }
            TcpSignal::Fin => {
                if c.fin[side as usize] {
                    return Vec::new();
                }
                c.fin[side as usize] = true;
                let mut outs = Vec::new();
                if c.open {
                    outs.push(to_other(Frame::Tcp(TcpSignal::Fin, other.conn)));
                    if c.fin == [true; 2] {
                        self.remove_conn(key);
                    }
                } else if side == Side::Dialler {
                    c.pending.push(Frame::Tcp(TcpSignal::Fin, other.conn));
                }
                outs
            }
            TcpSignal::Reset => {
                self.remove_conn(key);
                vec![to_other(Frame::Tcp(TcpSignal::Reset, other.conn))]
            }
        }
    }

    fn data(&mut self, me: Origin, conn: u32, bytes: Vec<u8>) -> Vec<Out> {
        let Some(&(key, side)) = self.conn_ids.get(&(me.client, conn)) else {
            return vec![Out::Send {
                to: me.client,
                frame: Frame::Tcp(TcpSignal::Reset, conn),
            }];
        };
        let c = self.conns.get_mut(&key).expect("an indexed connection");
        let other = c.end(side.other());
        if c.fin[side as usize] {
            return Vec::new();
        }
        if c.open {
            return vec![Out::Stream {
                from: me,
                to: other.origin,
                frame: Frame::TcpData {
                    conn: other.conn,
                    bytes,
                },
            }];
        }
        if side == Side::Acceptor {
            return Vec::new();
        }
        c.pending_bytes += bytes.len();
        if c.pending_bytes > MAX_PENDING {
            self.remove_conn(key);
            return vec![
                Out::Log(format!(
                    "seat {}: over {MAX_PENDING} bytes before seat {} accepted, reset",
                    me.seat, other.origin.seat
                )),
                Out::Stream {
                    from: me,
                    to: other.origin,
                    frame: Frame::Tcp(TcpSignal::Reset, other.conn),
                },
                Out::Send {
                    to: me.client,
                    frame: Frame::Tcp(TcpSignal::Reset, conn),
                },
            ];
        }
        c.pending.push(Frame::TcpData {
            conn: other.conn,
            bytes,
        });
        Vec::new()
    }

    fn put(&mut self, seat: u8, record: SessionRecord) -> Vec<Out> {
        let outs = self
            .members
            .values()
            .map(|m| Out::Send {
                to: m.client,
                frame: Frame::Session {
                    host_seat: seat,
                    record: record.clone(),
                },
            })
            .collect();
        self.sessions.insert((seat, record.xnkid), record);
        outs
    }

    fn del(&mut self, seat: u8, xnkid: Xnkid) -> Vec<Out> {
        if self.sessions.remove(&(seat, xnkid)).is_none() {
            return Vec::new();
        }
        self.members
            .values()
            .map(|m| Out::Send {
                to: m.client,
                frame: Frame::SessionDel {
                    host_seat: seat,
                    xnkid,
                },
            })
            .collect()
    }

    fn line(&self, seat: u8, dst: u8, text: Vec<u8>) -> Vec<Out> {
        self.members
            .iter()
            .filter(|&(&s, _)| s != seat && (dst == ALL_OTHERS || dst == s))
            .map(|(_, m)| Out::Send {
                to: m.client,
                frame: Frame::Line {
                    seat,
                    text: text.clone(),
                },
            })
            .collect()
    }

    /// REGISTER from a datagram socket, claiming a seat. False when no one holds that seat.
    /// An address belongs to one member at a time.
    pub fn register_udp(&mut self, seat: u8, addr: SocketAddr) -> bool {
        if !self.members.contains_key(&seat) {
            return false;
        }
        for (&s, m) in self.members.iter_mut() {
            if s == seat {
                m.udp = Some(addr);
            } else if m.udp == Some(addr) {
                m.udp = None;
            }
        }
        true
    }

    /// Where a datagram from that socket to dst goes: the sender's seat and (seat, address) of
    /// every receiver. None for a socket that has not registered.
    pub fn datagram_route(&self, from: SocketAddr, dst: u8) -> Option<(u8, Vec<(u8, SocketAddr)>)> {
        let (&src, _) = self.members.iter().find(|(_, m)| m.udp == Some(from))?;
        let targets = self
            .members
            .iter()
            .filter(|&(&s, _)| s != src && (dst == ALL_OTHERS || dst == s))
            .filter_map(|(&s, m)| Some((s, m.udp?)))
            .collect();
        Some((src, targets))
    }
}
