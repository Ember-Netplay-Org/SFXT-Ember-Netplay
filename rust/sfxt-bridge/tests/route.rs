//! The room's switch (src/route.rs) as pure state: seats and DENY, what a join and a leave send
//! and in which order, virtual TCP, sessions, LINE and datagram routing.
use std::net::SocketAddr;

use sfxt_bridge::link::*;
use sfxt_bridge::route::*;
use sfxt_bridge::seat::{in_addr, xnaddr, SeatTable};

const NONCE: RoomNonce = [1, 2, 3, 4, 5, 6, 7, 8];

fn hello(xuid: u64, seat: u8) -> Frame {
    Frame::Hello(Hello {
        version: VERSION,
        pid: 1,
        requested_seat: seat,
        port_base: 17000,
        xuid,
        name: format!("p{xuid}"),
    })
}

fn router() -> Router {
    Router::new(SeatTable::new(NONCE))
}

fn sends_to(outs: &[Out], client: ClientId) -> Vec<Frame> {
    outs.iter()
        .filter_map(|o| match o {
            Out::Send { to, frame } if *to == client => Some(frame.clone()),
            Out::Stream { to, frame, .. } if to.client == client => Some(frame.clone()),
            _ => None,
        })
        .collect()
}

#[test]
fn seat_then_members_then_sessions() {
    let mut r = router();
    r.frame(1, hello(10, ANY_SEAT));
    let record = SessionRecord {
        xnkid: [0x81; 8],
        ..SessionRecord::default()
    };
    r.frame(1, Frame::SessionPut(record.clone()));
    let outs = r.frame(2, hello(20, ANY_SEAT));
    let to2 = sends_to(&outs, 2);
    assert!(
        matches!(&to2[0], Frame::Seat(s) if s.seat == 1 && s.gen == 1 && s.room_nonce == NONCE)
    );
    assert!(matches!(&to2[1], Frame::Member(m) if m.seat == 0 && m.up));
    assert!(matches!(&to2[2], Frame::Member(m) if m.seat == 1 && m.up && m.xuid == 20));
    assert_eq!(
        to2[3],
        Frame::Session {
            host_seat: 0,
            record
        }
    );
    let to1 = sends_to(&outs, 1);
    assert!(matches!(&to1[..], [Frame::Member(m)] if m.seat == 1 && m.name == "p20"));
    assert!(outs.contains(&Out::Print("SEAT 1 1".into())));
    assert!(outs.contains(&Out::Print("MEMBER 1 up p20".into())));
}

#[test]
fn deny_rules() {
    let mut r = router();
    let mut old = hello(1, ANY_SEAT);
    if let Frame::Hello(h) = &mut old {
        h.version = 2;
    }
    let outs = r.frame(1, old);
    assert_eq!(sends_to(&outs, 1), [Frame::Deny(DenyReason::Version)]);
    assert!(outs.contains(&Out::Close(1)));
    for c in 0..6 {
        r.frame(10 + c, hello(100 + c, ANY_SEAT));
    }
    assert_eq!(
        sends_to(&r.frame(20, hello(100, ANY_SEAT)), 20),
        [Frame::Deny(DenyReason::DuplicateXuid)]
    );
    assert_eq!(
        sends_to(&r.frame(21, hello(999, ANY_SEAT)), 21),
        [Frame::Deny(DenyReason::Full)]
    );
    assert_eq!(r.member_count(), 6);
    // A denied link is not a member: its close changes nothing.
    assert!(r.leave(21).is_empty());
}

#[test]
fn frames_before_hello_close_the_link() {
    let mut r = router();
    let outs = r.frame(1, Frame::Bye);
    assert!(outs.contains(&Out::Close(1)));
    r.frame(1, hello(1, ANY_SEAT));
    let outs = r.frame(1, hello(1, ANY_SEAT));
    assert!(outs.contains(&Out::Close(1)));
    assert_eq!(r.member_count(), 0, "a second HELLO ends the member");
}

fn open(r: &mut Router, from: ClientId, conn: u32, dst_seat: u8) -> u32 {
    let outs = r.frame(
        from,
        Frame::TcpOpen(TcpOpen {
            conn,
            src_port: 1000,
            dst_seat,
            dst_port: 1000,
        }),
    );
    match &outs[..] {
        [Out::Stream {
            frame: Frame::TcpIncoming(i),
            ..
        }] => i.conn,
        other => panic!("{other:?}"),
    }
}

#[test]
fn data_before_accept_waits_for_it() {
    let mut r = router();
    r.frame(1, hello(1, 0));
    r.frame(2, hello(2, 1));
    let bid = open(&mut r, 1, 7, 1);
    assert!(bid & BRIDGE_CONN_BIT != 0);
    let early = Frame::TcpData {
        conn: 7,
        bytes: vec![1, 2, 3],
    };
    assert!(r.frame(1, early).is_empty());
    assert!(r.frame(1, Frame::Tcp(TcpSignal::Fin, 7)).is_empty());
    let outs = r.frame(2, Frame::Tcp(TcpSignal::Accepted, bid));
    assert_eq!(sends_to(&outs, 1), [Frame::Tcp(TcpSignal::Accepted, 7)]);
    assert_eq!(
        sends_to(&outs, 2),
        [
            Frame::TcpData {
                conn: bid,
                bytes: vec![1, 2, 3]
            },
            Frame::Tcp(TcpSignal::Fin, bid)
        ]
    );
    let outs = r.frame(2, Frame::Tcp(TcpSignal::Fin, bid));
    assert_eq!(sends_to(&outs, 1), [Frame::Tcp(TcpSignal::Fin, 7)]);
    assert_eq!(r.conn_count(), 0, "both FINs end it");
}

#[test]
fn refusals_and_resets() {
    let mut r = router();
    r.frame(1, hello(1, 0));
    r.frame(2, hello(2, 1));
    // No member at seat 4.
    let outs = r.frame(
        1,
        Frame::TcpOpen(TcpOpen {
            conn: 1,
            src_port: 1000,
            dst_seat: 4,
            dst_port: 1000,
        }),
    );
    assert_eq!(sends_to(&outs, 1), [Frame::Tcp(TcpSignal::Refused, 1)]);
    let bid = open(&mut r, 1, 2, 1);
    let outs = r.frame(2, Frame::Tcp(TcpSignal::Refused, bid));
    assert_eq!(sends_to(&outs, 1), [Frame::Tcp(TcpSignal::Refused, 2)]);
    assert_eq!(r.conn_count(), 0);
    // Unknown data is answered with RESET.
    let outs = r.frame(
        1,
        Frame::TcpData {
            conn: 2,
            bytes: vec![0],
        },
    );
    assert_eq!(sends_to(&outs, 1), [Frame::Tcp(TcpSignal::Reset, 2)]);
    // A reused id is refused, the first connection stays.
    let bid = open(&mut r, 1, 3, 1);
    let outs = r.frame(
        1,
        Frame::TcpOpen(TcpOpen {
            conn: 3,
            src_port: 1000,
            dst_seat: 1,
            dst_port: 1000,
        }),
    );
    assert_eq!(sends_to(&outs, 1), [Frame::Tcp(TcpSignal::Refused, 3)]);
    r.frame(2, Frame::Tcp(TcpSignal::Accepted, bid));
    let outs = r.frame(2, Frame::Tcp(TcpSignal::Reset, bid));
    assert_eq!(sends_to(&outs, 1), [Frame::Tcp(TcpSignal::Reset, 3)]);
    assert_eq!(r.conn_count(), 0);
}

#[test]
fn pending_overflow_resets_both() {
    let mut r = router();
    r.frame(1, hello(1, 0));
    r.frame(2, hello(2, 1));
    let bid = open(&mut r, 1, 9, 1);
    let chunk = vec![0u8; 16 * 1024];
    for _ in 0..MAX_PENDING / chunk.len() {
        assert!(r
            .frame(
                1,
                Frame::TcpData {
                    conn: 9,
                    bytes: chunk.clone()
                }
            )
            .is_empty());
    }
    let outs = r.frame(
        1,
        Frame::TcpData {
            conn: 9,
            bytes: vec![1],
        },
    );
    assert_eq!(sends_to(&outs, 1), [Frame::Tcp(TcpSignal::Reset, 9)]);
    assert_eq!(sends_to(&outs, 2), [Frame::Tcp(TcpSignal::Reset, bid)]);
    assert_eq!(r.conn_count(), 0);
}

#[test]
fn leave_cleans_up_in_order() {
    let mut r = router();
    r.frame(1, hello(1, 0));
    r.frame(2, hello(2, 1));
    r.frame(3, hello(3, 2));
    let open_bid = open(&mut r, 2, 1, 0);
    r.frame(1, Frame::Tcp(TcpSignal::Accepted, open_bid));
    open(&mut r, 3, 1, 1); // seat 2 dials seat 1, not accepted yet
    open(&mut r, 2, 2, 2); // seat 1 dials seat 2, seat 2 not accepted
    let record = SessionRecord {
        xnkid: [0x82; 8],
        ..SessionRecord::default()
    };
    r.frame(2, Frame::SessionPut(record));
    let outs = r.leave(2);
    // The open one is reset, the dialler waiting on seat 1 is refused, seat 2's INCOMING
    // from seat 1 is reset.
    let down = Frame::Member(Member {
        seat: 1,
        gen: 1,
        up: false,
        ina: in_addr(1, 1),
        xnaddr: xnaddr(1, 1, &NONCE),
        xuid: 2,
        rtt_ms: RTT_UNKNOWN,
        name: "p2".into(),
    });
    assert_eq!(
        sends_to(&outs, 1),
        [
            Frame::Tcp(TcpSignal::Reset, open_bid),
            Frame::SessionDel {
                host_seat: 1,
                xnkid: [0x82; 8]
            },
            down,
        ]
    );
    let to3 = sends_to(&outs, 3);
    assert_eq!(to3[0], Frame::Tcp(TcpSignal::Refused, 1));
    assert!(matches!(to3[1], Frame::Tcp(TcpSignal::Reset, id) if id & BRIDGE_CONN_BIT != 0));
    assert!(matches!(&to3[3], Frame::Member(m) if m.seat == 1 && !m.up && m.rtt_ms == RTT_UNKNOWN));
    assert_eq!(r.conn_count(), 0);
    assert_eq!(r.session_count(), 0);
    assert!(outs.contains(&Out::Print("MEMBER 1 down".into())));
    assert_eq!(outs.last(), Some(&Out::Left { client: 2, seat: 1 }));
    // The seat comes back with a new generation.
    let outs = r.frame(4, hello(4, 1));
    assert!(matches!(&sends_to(&outs, 4)[0], Frame::Seat(s) if s.seat == 1 && s.gen == 2));
}

#[test]
fn lines_and_datagrams_route_by_seat() {
    let mut r = router();
    for c in 1..=3 {
        r.frame(c, hello(c, ANY_SEAT));
    }
    let outs = r.frame(
        1,
        Frame::Line {
            seat: ALL_OTHERS,
            text: b"bslots 1 3".to_vec(),
        },
    );
    assert_eq!(outs.len(), 2);
    assert!(outs.iter().all(|o| matches!(
        o,
        Out::Send {
            frame: Frame::Line { seat: 0, .. },
            ..
        }
    )));
    assert_eq!(
        r.frame(
            1,
            Frame::Line {
                seat: 2,
                text: vec![]
            }
        )
        .len(),
        1
    );
    assert!(
        r.frame(
            1,
            Frame::Line {
                seat: 0,
                text: vec![]
            }
        )
        .is_empty(),
        "not to itself"
    );
    assert!(
        r.frame(
            1,
            Frame::Line {
                seat: 5,
                text: vec![]
            }
        )
        .is_empty(),
        "no one there"
    );

    let addr = |p: u16| SocketAddr::from(([127, 0, 0, 1], p));
    assert!(
        r.datagram_route(addr(5000), ALL_OTHERS).is_none(),
        "not registered"
    );
    assert!(r.register_udp(0, addr(5000)));
    assert!(r.register_udp(1, addr(5001)));
    assert!(!r.register_udp(4, addr(5004)));
    assert_eq!(
        r.datagram_route(addr(5000), ALL_OTHERS),
        Some((0, vec![(1, addr(5001))]))
    );
    assert!(r.register_udp(2, addr(5002)));
    assert_eq!(
        r.datagram_route(addr(5002), 0),
        Some((2, vec![(0, addr(5000))]))
    );
    assert_eq!(r.datagram_route(addr(5002), 2), Some((2, vec![])));
    // Re-registering an address moves it.
    assert!(r.register_udp(1, addr(5000)));
    assert_eq!(r.datagram_route(addr(5000), ALL_OTHERS).unwrap().0, 1);
}

#[test]
fn a_bridge_host_keeps_its_seat_and_ignores_requests() {
    let mut r = Router::for_host(SeatTable::new(NONCE), 0);
    // A guest before the host's own xlive: not seat 0, whatever it asks.
    let outs = r.frame(10, hello(10, 0));
    assert!(matches!(&sends_to(&outs, 10)[0], Frame::Seat(s) if s.seat == 1));
    assert!(
        !outs.iter().any(|o| matches!(o, Out::Log(_))),
        "a request is not a mistake here"
    );
    r.own_link(1);
    let outs = r.frame(1, hello(1, 4));
    assert!(matches!(&sends_to(&outs, 1)[0], Frame::Seat(s) if s.seat == 0 && s.gen == 1));
    for c in 11..=14 {
        r.frame(c, hello(c, ANY_SEAT));
    }
    assert_eq!(r.member_count(), 6);
    let outs = r.frame(15, hello(15, ANY_SEAT));
    assert_eq!(sends_to(&outs, 15), [Frame::Deny(DenyReason::Full)]);
    // The host's xlive comes back on a new link: seat 0 again, a new generation; a guest that
    // leaves frees its seat for the next guest only.
    r.leave(1);
    r.leave(10);
    let outs = r.frame(16, hello(16, ANY_SEAT));
    assert!(matches!(&sends_to(&outs, 16)[0], Frame::Seat(s) if s.seat == 1 && s.gen == 2));
    assert_eq!(
        sends_to(&r.frame(17, hello(17, ANY_SEAT)), 17),
        [Frame::Deny(DenyReason::Full)]
    );
    r.own_link(2);
    let outs = r.frame(2, hello(2, ANY_SEAT));
    assert!(matches!(&sends_to(&outs, 2)[0], Frame::Seat(s) if s.seat == 0 && s.gen == 2));
    assert_eq!(r.datagram_targets(0, ALL_OTHERS), [1, 2, 3, 4, 5]);
    assert_eq!(r.datagram_targets(3, 1), [1]);
    assert_eq!(r.datagram_targets(3, 3), Vec::<u8>::new());
    assert_eq!((r.client_at(0), r.gen(0)), (Some(2), Some(2)));
}

fn rtts(outs: &[Out], to: ClientId) -> Vec<(u8, u16)> {
    sends_to(outs, to)
        .into_iter()
        .filter_map(|f| match f {
            Frame::Member(m) => Some((m.seat, m.rtt_ms)),
            _ => None,
        })
        .collect()
}

#[test]
fn rtt_is_both_hops_and_resent_when_it_moves() {
    let mut r = Router::for_host(SeatTable::new(NONCE), 0);
    r.own_link(1);
    r.frame(1, hello(1, ANY_SEAT));
    // Measured before HELLO: the join already carries it.
    assert!(r.update_rtt(2, 40).is_empty(), "not seated yet");
    let outs = r.frame(2, hello(2, ANY_SEAT));
    assert_eq!(rtts(&outs, 2), [(0, 40), (1, 0)]);
    assert_eq!(rtts(&outs, 1), [(1, 40)]);
    r.update_rtt(3, 10);
    let outs = r.frame(3, hello(3, ANY_SEAT));
    assert_eq!(
        rtts(&outs, 3),
        [(0, 10), (1, 50), (2, 0)],
        "a relayed pair: both hops"
    );
    assert_eq!(rtts(&outs, 2), [(2, 50)]);
    // A move under 2 ms is not told; 2 ms or more is, to everyone who sees that hop.
    assert!(r.update_rtt(3, 11).is_empty());
    let outs = r.update_rtt(3, 12);
    assert_eq!(rtts(&outs, 1), [(2, 12)]);
    assert_eq!(rtts(&outs, 2), [(2, 52)]);
    assert_eq!(rtts(&outs, 3), [(0, 12), (1, 52)]);
    // Nothing moved since: nothing again.
    assert!(r.update_rtt(3, 12).is_empty());
    // Two hops move in one sweep: one MEMBER per pair, with the end-of-sweep sum.
    let outs = r.update_rtts(&[(2, 50), (3, 20)]);
    assert_eq!(rtts(&outs, 1), [(1, 50), (2, 20)]);
    assert_eq!(
        rtts(&outs, 2),
        [(0, 50), (2, 70)],
        "seat 2 told once, not 60 then 70"
    );
    assert_eq!(rtts(&outs, 3), [(0, 20), (1, 70)]);
    assert!(r.update_rtts(&[(2, 50), (3, 20)]).is_empty());
    // The hub never measures: 0 for everyone, as before.
    let mut hub = router();
    hub.frame(1, hello(1, ANY_SEAT));
    let outs = hub.frame(2, hello(2, ANY_SEAT));
    assert_eq!(rtts(&outs, 2), [(0, 0), (1, 0)]);
}

#[test]
fn a_measured_round_trip_replaces_the_hop_sum() {
    let mut r = Router::for_host(SeatTable::new(NONCE), 0);
    r.own_link(1);
    r.frame(1, hello(1, ANY_SEAT));
    r.update_rtt(2, 1);
    r.frame(2, hello(2, ANY_SEAT));
    r.update_rtt(3, 1);
    r.frame(3, hello(3, ANY_SEAT));
    // The host's xlive and guest 2 hear the round trip measured between them (DELAY); the hop
    // sums stay for the pair nobody measured here.
    let outs = r.update_pair_rtts(&[(1, 1, 300), (2, 0, 300)]);
    assert_eq!(rtts(&outs, 1), [(1, 300)]);
    assert_eq!(rtts(&outs, 2), [(0, 300)]);
    assert!(rtts(&outs, 3).is_empty());
    // Under 2 ms is not told again; the hops moving does not override a measured pair.
    assert!(r.update_pair_rtts(&[(1, 1, 301)]).is_empty());
    let outs = r.update_rtts(&[(2, 30)]);
    assert!(rtts(&outs, 1).is_empty(), "measured, not the hops");
    assert_eq!(rtts(&outs, 3), [(1, 31)]);
    // Unseated links, a member's own seat and empty seats are ignored.
    assert!(r
        .update_pair_rtts(&[(9, 1, 50), (1, 0, 50), (1, 5, 50)])
        .is_empty());
    // A member that leaves takes its measures with it: back at its seat, the hops again.
    r.leave(2);
    let outs = r.frame(4, hello(4, ANY_SEAT));
    assert_eq!(rtts(&outs, 1), [(1, 0)]);
}
