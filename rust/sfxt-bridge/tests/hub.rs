//! `sfxt-bridge hub` end to end (BUILD_PLAN §3 BR1): the real binary, and fake xlives written
//! from I2 with the crate's codec (tests/common). Every hub listens on a free port
//! (`--link 0`); the GGPO tests probe for free port bases.
mod common;

use std::io::{BufRead, BufReader};
use std::net::{Ipv4Addr, SocketAddr};
use std::process::{Command, Stdio};
use std::sync::mpsc as std_mpsc;
use std::time::{Duration, Instant};

use common::*;
use sfxt_bridge::link::{
    DatagramKind, DenyReason, Frame, SessionRecord, TcpSignal, ALL_OTHERS, ANY_SEAT, MAX_TCP_CHUNK,
};
use sfxt_bridge::seat;
use tokio::io::AsyncWriteExt;
use tokio::net::UdpSocket;
#[tokio::test(flavor = "multi_thread")]
async fn seats_by_order_and_by_request_then_deny() {
    let mut hub = Bridge::hub(&[]);
    let a = Xlive::join(hub.link, hello(1, ANY_SEAT, 0)).await;
    let b = Xlive::join(hub.link, hello(2, ANY_SEAT, 0)).await;
    let c = Xlive::join(hub.link, hello(3, 5, 0)).await;
    let d = Xlive::join(hub.link, hello(4, 5, 0)).await;
    assert_eq!((a.seat, b.seat, c.seat, d.seat), (0, 1, 5, 2));
    assert!([&b, &c, &d]
        .iter()
        .all(|x| x.gen == 1 && x.nonce == a.nonce));
    let e = Xlive::join(hub.link, hello(5, ANY_SEAT, 0)).await;
    let f = Xlive::join(hub.link, hello(6, 3, 0)).await;
    assert_eq!((e.seat, f.seat), (3, 4));
    hub.wait_line(|l| l == "SEAT 5 1");
    hub.wait_line(|l| l == "MEMBER 4 up x6");
    // The seventh, a duplicate XUID, an old link version.
    assert_eq!(
        denied(hub.link, hello(7, ANY_SEAT, 0)).await,
        DenyReason::Full
    );
    drop(f);
    hub.wait_line(|l| l == "MEMBER 4 down");
    assert_eq!(
        denied(hub.link, hello(1, ANY_SEAT, 0)).await,
        DenyReason::DuplicateXuid
    );
    let mut old = hello(8, ANY_SEAT, 0);
    old.version = 2;
    assert_eq!(denied(hub.link, old).await, DenyReason::Version);
    // The seat that came free is handed out again, with the next generation.
    let g = Xlive::join(hub.link, hello(9, ANY_SEAT, 0)).await;
    assert_eq!((g.seat, g.gen), (4, 2));
}

#[tokio::test(flavor = "multi_thread")]
async fn members_fan_out_on_join_and_leave() {
    let mut hub = Bridge::hub(&[]);
    let mut a = Xlive::join(hub.link, hello(10, ANY_SEAT, 0)).await;
    assert_eq!(a.member(0, true).await.xuid, 10);
    let mut b = Xlive::join(hub.link, hello(11, ANY_SEAT, 0)).await;
    // b gets every member in seat order, itself included.
    let m0 = b.member(0, true).await;
    assert_eq!((m0.gen, m0.xuid, m0.name.as_str()), (1, 10, "x10"));
    assert_eq!(m0.xnaddr, seat::xnaddr(0, 1, &b.nonce));
    assert_eq!(b.member(1, true).await.xuid, 11);
    let m1 = a.member(1, true).await;
    assert_eq!(
        (m1.ina, m1.xuid, m1.name.as_str()),
        (seat::in_addr(1, 1), 11, "x11")
    );
    // A dropped link and a BYE both end the member.
    drop(b);
    let down = a.member(1, false).await;
    assert_eq!((down.gen, down.xuid), (1, 11));
    hub.wait_line(|l| l == "MEMBER 1 down");
    let mut b = Xlive::join(hub.link, hello(11, ANY_SEAT, 0)).await;
    assert_eq!((b.seat, b.gen), (1, 2), "a rejoin gets a new generation");
    assert_eq!(a.member(1, true).await.ina, seat::in_addr(1, 2));
    b.send(Frame::Bye).await;
    closed(&mut b.reader).await;
    assert_eq!(a.member(1, false).await.gen, 2);
}

fn record(tag: u8) -> SessionRecord {
    SessionRecord {
        xnkid: [0x80 | tag, 1, 2, 3, 4, 5, 6, tag],
        xnkey: [tag; 16],
        flags: 0x23,
        max_public: 4,
        filled_public: 1,
        qos_enabled: true,
        qos: vec![tag; 12],
        contexts: vec![(0x800A, 0), (0x800B, 2)],
        ..SessionRecord::default()
    }
}

#[tokio::test(flavor = "multi_thread")]
async fn sessions_are_broadcast_and_leave_with_their_host() {
    let hub = Bridge::hub(&[]);
    let mut a = Xlive::join(hub.link, hello(20, ANY_SEAT, 0)).await;
    let mut b = Xlive::join(hub.link, hello(21, ANY_SEAT, 0)).await;
    let is_session = |f: &Frame| matches!(f, Frame::Session { .. } | Frame::SessionDel { .. });
    a.send(Frame::SessionPut(record(1))).await;
    let want = Frame::Session {
        host_seat: 0,
        record: record(1),
    };
    assert_eq!(a.recv_until(is_session).await, want, "the sender too");
    assert_eq!(b.recv_until(is_session).await, want);
    // A later member gets what is stored.
    let mut c = Xlive::join(hub.link, hello(22, ANY_SEAT, 0)).await;
    assert_eq!(c.recv_until(is_session).await, want);
    // An explicit delete, then a host that goes down with a session up.
    a.send(Frame::SessionDel {
        host_seat: 0,
        xnkid: record(1).xnkid,
    })
    .await;
    let del = Frame::SessionDel {
        host_seat: 0,
        xnkid: record(1).xnkid,
    };
    assert_eq!(b.recv_until(is_session).await, del);
    assert_eq!(c.recv_until(is_session).await, del);
    a.send(Frame::SessionPut(record(2))).await;
    assert!(matches!(
        b.recv_until(is_session).await,
        Frame::Session { host_seat: 0, .. }
    ));
    assert!(matches!(
        c.recv_until(is_session).await,
        Frame::Session { host_seat: 0, .. }
    ));
    drop(a);
    let del = Frame::SessionDel {
        host_seat: 0,
        xnkid: record(2).xnkid,
    };
    for x in [&mut b, &mut c] {
        assert_eq!(x.recv_until(is_session).await, del);
        x.member(0, false).await;
    }
}

#[tokio::test(flavor = "multi_thread")]
async fn tcp_open_accept_a_mebibyte_both_ways_then_fin() {
    let hub = Bridge::hub(&[]);
    let mut a = Xlive::join(hub.link, hello(30, ANY_SEAT, 0)).await;
    let mut b = Xlive::join(hub.link, hello(31, ANY_SEAT, 0)).await;
    let bid = a.dial(&mut b, 1).await;
    let pattern = |seed: u32, n: usize| -> Vec<u8> {
        (0..n as u32)
            .map(|i| (i.wrapping_mul(2654435761) ^ seed) as u8)
            .collect()
    };
    let up = pattern(0xA5, 1 << 20);
    let down = pattern(0x5A, 1 << 20);
    for chunk in up.chunks(MAX_TCP_CHUNK) {
        a.send(Frame::TcpData {
            conn: 1,
            bytes: chunk.to_vec(),
        })
        .await;
    }
    a.send(Frame::Tcp(TcpSignal::Fin, 1)).await;
    for chunk in down.chunks(MAX_TCP_CHUNK - 7) {
        b.send(Frame::TcpData {
            conn: bid,
            bytes: chunk.to_vec(),
        })
        .await;
    }
    b.send(Frame::Tcp(TcpSignal::Fin, bid)).await;
    async fn drain(x: &mut Xlive, conn: u32) -> Vec<u8> {
        let mut got = Vec::new();
        loop {
            match x.recv().await {
                Frame::TcpData { conn: c, bytes } if c == conn => got.extend(bytes),
                Frame::Tcp(TcpSignal::Fin, c) if c == conn => return got, // recv 0
                Frame::Member(_) => {}
                other => panic!("{other:?}"),
            }
        }
    }
    assert!(
        drain(&mut b, bid).await == up,
        "a -> b in order, byte for byte"
    );
    assert!(
        drain(&mut a, 1).await == down,
        "b -> a in order, byte for byte"
    );
    // Both FINs ended it: data now is answered with RESET.
    a.send(Frame::TcpData {
        conn: 1,
        bytes: vec![1],
    })
    .await;
    assert_eq!(a.recv().await, Frame::Tcp(TcpSignal::Reset, 1));
}

#[tokio::test(flavor = "multi_thread")]
async fn tcp_refused_within_a_second() {
    let hub = Bridge::hub(&[]);
    let mut a = Xlive::join(hub.link, hello(40, ANY_SEAT, 0)).await;
    let mut b = Xlive::join(hub.link, hello(41, ANY_SEAT, 0)).await;
    let tcp = |f: &Frame| matches!(f, Frame::Tcp(..));
    // No one at seat 4.
    let t = Instant::now();
    a.send(open(1, 4)).await;
    assert_eq!(a.recv_until(tcp).await, Frame::Tcp(TcpSignal::Refused, 1));
    assert!(t.elapsed() < Duration::from_secs(1));
    // b has no listener on the port, so its xlive refuses.
    let t = Instant::now();
    a.send(open(2, b.seat)).await;
    let Frame::TcpIncoming(i) = b.recv_until(|f| matches!(f, Frame::TcpIncoming(_))).await else {
        unreachable!()
    };
    b.send(Frame::Tcp(TcpSignal::Refused, i.conn)).await;
    assert_eq!(a.recv_until(tcp).await, Frame::Tcp(TcpSignal::Refused, 2));
    assert!(t.elapsed() < Duration::from_secs(1));
    // An id in use is refused; the first connection is unharmed.
    let bid = a.dial(&mut b, 3).await;
    a.send(open(3, b.seat)).await;
    assert_eq!(a.recv_until(tcp).await, Frame::Tcp(TcpSignal::Refused, 3));
    a.send(Frame::TcpData {
        conn: 3,
        bytes: b"still here".to_vec(),
    })
    .await;
    assert_eq!(
        b.recv_until(|f| matches!(f, Frame::TcpData { .. })).await,
        Frame::TcpData {
            conn: bid,
            bytes: b"still here".to_vec()
        }
    );
}

#[tokio::test(flavor = "multi_thread")]
async fn member_drop_resets_its_streams() {
    let hub = Bridge::hub(&[]);
    let mut a = Xlive::join(hub.link, hello(50, ANY_SEAT, 0)).await;
    let mut b = Xlive::join(hub.link, hello(51, ANY_SEAT, 0)).await;
    let mut c = Xlive::join(hub.link, hello(52, ANY_SEAT, 0)).await;
    a.dial(&mut b, 1).await;
    // c dials b, which never accepts; data sent meanwhile waits in the hub.
    c.send(open(7, b.seat)).await;
    b.recv_until(|f| matches!(f, Frame::TcpIncoming(_))).await;
    c.send(Frame::TcpData {
        conn: 7,
        bytes: vec![1, 2],
    })
    .await;
    drop(b);
    let tcp = |f: &Frame| matches!(f, Frame::Tcp(..));
    assert_eq!(a.recv_until(tcp).await, Frame::Tcp(TcpSignal::Reset, 1));
    assert_eq!(c.recv_until(tcp).await, Frame::Tcp(TcpSignal::Refused, 7));
    a.member(1, false).await;
}

#[tokio::test(flavor = "multi_thread")]
async fn lines_fan_out_by_seat() {
    let hub = Bridge::hub(&[]);
    let mut a = Xlive::join(hub.link, hello(60, ANY_SEAT, 0)).await;
    let mut b = Xlive::join(hub.link, hello(61, ANY_SEAT, 0)).await;
    let mut c = Xlive::join(hub.link, hello(62, ANY_SEAT, 0)).await;
    let line = |f: &Frame| matches!(f, Frame::Line { .. });
    a.send(Frame::Line {
        seat: ALL_OTHERS,
        text: b"bslots 1 3".to_vec(),
    })
    .await;
    let want = Frame::Line {
        seat: 0,
        text: b"bslots 1 3".to_vec(),
    };
    assert_eq!(b.recv_until(line).await, want);
    assert_eq!(c.recv_until(line).await, want);
    a.send(Frame::Line {
        seat: 2,
        text: b"to c".to_vec(),
    })
    .await;
    b.send(Frame::Line {
        seat: 0,
        text: b"to a".to_vec(),
    })
    .await;
    assert_eq!(
        c.recv_until(line).await,
        Frame::Line {
            seat: 0,
            text: b"to c".to_vec()
        }
    );
    assert_eq!(
        a.recv_until(line).await,
        Frame::Line {
            seat: 1,
            text: b"to a".to_vec()
        },
        "a's own line is not echoed to it"
    );
    // Nothing for b: its next frame is the MEMBER down of c.
    drop(c);
    assert!(matches!(b.recv().await, Frame::Member(m) if m.seat == 2 && !m.up));
}

#[tokio::test(flavor = "multi_thread")]
async fn a_malformed_frame_ends_the_link() {
    let hub = Bridge::hub(&[]);
    let mut a = Xlive::join(hub.link, hello(70, ANY_SEAT, 0)).await;
    let mut b = Xlive::join(hub.link, hello(71, ANY_SEAT, 0)).await;
    b.writer.write_all(&[1, 0, 0, 0, 0x7E]).await.unwrap();
    closed(&mut b.reader).await;
    a.member(1, false).await;
}

#[tokio::test(flavor = "multi_thread")]
async fn datagrams_at_60_hz_from_four_members() {
    const SECONDS: u32 = 10;
    const RATE: u32 = 60;
    let hub = Bridge::hub(&[]);
    let mut members = Vec::new();
    for i in 0..4 {
        let x = Xlive::join(hub.link, hello(80 + i, ANY_SEAT, 0)).await;
        x.register().await;
        members.push(std::sync::Arc::new(x));
    }
    let payload = |src: u8, n: u32| -> Vec<u8> {
        let mut p = vec![src];
        p.extend_from_slice(&n.to_le_bytes());
        p.extend((0..100u32).map(|i| (i * 7 + n) as u8 ^ src));
        p
    };
    let total = SECONDS * RATE;
    let mut tasks = Vec::new();
    for x in &members {
        let x = x.clone();
        tasks.push(tokio::spawn(async move {
            let mut tick = tokio::time::interval(Duration::from_secs(1) / RATE);
            for n in 0..total {
                tick.tick().await;
                // VDP to everyone else; a unicast UDP to the next seat every 10th.
                x.send_datagram(DatagramKind::Vdp, ALL_OTHERS, 1000, &payload(x.seat, n))
                    .await;
                if n % 10 == 0 {
                    let to = (x.seat + 1) % 4;
                    x.send_datagram(DatagramKind::Udp, to, 1001, &payload(x.seat, n))
                        .await;
                }
            }
        }));
    }
    let mut readers = Vec::new();
    for x in &members {
        let x = x.clone();
        readers.push(tokio::spawn(async move {
            let mut vdp = [0u32; 4];
            let mut udp = [0u32; 4];
            let want_vdp = 3 * total;
            let want_udp = total / 10;
            while vdp.iter().sum::<u32>() < want_vdp || udp.iter().sum::<u32>() < want_udp {
                let Some((h, p)) = x.recv_datagram(Duration::from_secs(3)).await else {
                    break;
                };
                let src = usize::from(h.seat);
                assert_ne!(h.seat, x.seat);
                assert_eq!(p[0], h.seat, "source seat right");
                let n = u32::from_le_bytes(p[1..5].try_into().unwrap());
                assert_eq!(p, payload(h.seat, n), "byte for byte");
                match h.kind {
                    DatagramKind::Vdp => {
                        assert_eq!((h.src_port, h.dst_port), (1000, 1000));
                        vdp[src] += 1;
                    }
                    DatagramKind::Udp => {
                        assert_eq!((h.src_port, h.dst_port), (1001, 1001));
                        assert_eq!((h.seat + 1) % 4, x.seat);
                        udp[src] += 1;
                    }
                    DatagramKind::Register => panic!("a stray REGISTER"),
                }
            }
            (x.seat, vdp, udp)
        }));
    }
    for t in tasks {
        t.await.unwrap();
    }
    for r in readers {
        let (seat, vdp, udp) = r.await.unwrap();
        for src in 0..4u8 {
            let s = usize::from(src);
            if src == seat {
                assert_eq!((vdp[s], udp[s]), (0, 0));
            } else {
                assert_eq!(vdp[s], total, "seat {seat} from {src}: 100 % of the VDP");
                let want = if (src + 1) % 4 == seat { total / 10 } else { 0 };
                assert_eq!(udp[s], want, "seat {seat} from {src}: unicast UDP");
            }
        }
    }
}

#[tokio::test(flavor = "multi_thread")]
async fn ggpo_relays_between_sidecars_by_port() {
    let hub = Bridge::hub(&[]);
    let base: Vec<u16> = (0..3).map(|_| free_base()).collect();
    let _x0 = Xlive::join(hub.link, hello(90, 0, base[0])).await;
    let x1 = Xlive::join(hub.link, hello(91, 1, base[1])).await;
    let x2 = Xlive::join(hub.link, hello(92, 2, base[2])).await;
    let s1 = sidecar(base[1] + 9).await;
    let s2 = sidecar(base[2] + 9).await;
    // Instance 1 to B1+10+2 arrives at B2+9 from B2+10+1, and back.
    let src = ggpo_hop(&s1, base[1] + 10 + 2, &s2, b"ggpo 1->2").await;
    assert_eq!(
        src,
        SocketAddr::from((Ipv4Addr::LOCALHOST, base[2] + 10 + 1))
    );
    let src = ggpo_hop(&s2, base[2] + 10 + 1, &s1, b"ggpo 2->1").await;
    assert_eq!(
        src,
        SocketAddr::from((Ipv4Addr::LOCALHOST, base[1] + 10 + 2))
    );
    // A member's leave frees its ports and the others' ports for it.
    drop(x2);
    let freed = base[1] + 10 + 2;
    let deadline = Instant::now() + WAIT;
    while std::net::UdpSocket::bind((Ipv4Addr::LOCALHOST, freed)).is_err() {
        assert!(Instant::now() < deadline, "port {freed} still bound");
        tokio::time::sleep(Duration::from_millis(20)).await;
    }
    drop(x1);
}

#[tokio::test(flavor = "multi_thread")]
async fn impaired_hub_drops_delays_and_reports_stats() {
    let mut hub = Bridge::hub(&["--impair", "*:delay=40,jitter=10,loss=20", "--seed", "7"]);
    let base = [free_base(), free_base()];
    let a = Xlive::join(hub.link, hello(100, 0, base[0])).await;
    let b = Xlive::join(hub.link, hello(101, 1, base[1])).await;
    a.register().await;
    b.register().await;
    let t0 = Instant::now();
    let stamp = move |n: u32| -> Vec<u8> {
        let mut p = n.to_le_bytes().to_vec();
        p.extend_from_slice(&(t0.elapsed().as_micros() as u64).to_le_bytes());
        p
    };
    let latency_ms = move |p: &[u8]| -> f64 {
        let sent = u64::from_le_bytes(p[4..12].try_into().unwrap());
        (t0.elapsed().as_micros() as u64 - sent) as f64 / 1000.0
    };
    // Before any GGPO the link is not armed: delayed, never dropped.
    for n in 0..50 {
        a.send_datagram(DatagramKind::Vdp, 1, 1000, &stamp(n)).await;
        tokio::time::sleep(Duration::from_millis(2)).await;
    }
    let mut early = Vec::new();
    while early.len() < 50 {
        let (_, p) = b
            .recv_datagram(Duration::from_secs(1))
            .await
            .expect("unarmed: all 50 arrive");
        early.push(latency_ms(&p));
    }
    assert!(early.iter().all(|&ms| ms >= 39.0), "{early:?}");
    // One GGPO datagram arms 0 -> 1 (it may itself be dropped).
    let s0 = sidecar(base[0] + 9).await;
    let s1 = sidecar(base[1] + 9).await;
    tokio::time::sleep(Duration::from_millis(100)).await;
    s0.send_to(b"arm", (Ipv4Addr::LOCALHOST, base[0] + 10 + 1))
        .await
        .unwrap();
    let mut buf = [0u8; 64];
    let ggpo_arrived = tokio::time::timeout(Duration::from_millis(500), s1.recv_from(&mut buf))
        .await
        .is_ok();
    const N: u32 = 1000;
    // Read while sending, so no burst sits in the receive buffer.
    let b = std::sync::Arc::new(b);
    let reader = {
        let b = b.clone();
        tokio::spawn(async move {
            let mut late = Vec::new();
            while let Some((_, p)) = b.recv_datagram(Duration::from_millis(500)).await {
                late.push(latency_ms(&p));
            }
            late
        })
    };
    for n in 0..N {
        a.send_datagram(DatagramKind::Vdp, 1, 1000, &stamp(n)).await;
        if n % 4 == 0 {
            tokio::time::sleep(Duration::from_millis(1)).await;
        }
    }
    let late = reader.await.unwrap();
    let got = late.len() as f64 / f64::from(N);
    assert!((got - 0.8).abs() < 0.05, "delivered {got}");
    let mean = late.iter().sum::<f64>() / late.len() as f64;
    assert!(late.iter().all(|&ms| ms >= 39.0), "never early");
    assert!((40.0..60.0).contains(&mean), "mean latency {mean} ms");

    let stats = hub.leave();
    let words: Vec<&str> = stats.split(' ').collect();
    assert_eq!(
        (words[0], words[1], words[3], words[5]),
        ("STATS", "sent", "dropped", "delayed_ms_mean")
    );
    let sent: u64 = words[2].parse().unwrap();
    let dropped: u64 = words[4].parse().unwrap();
    let delay: f64 = words[6].parse().unwrap();
    // Sent counts the armed link only: the arming GGPO datagram and the N after it.
    assert_eq!(sent, u64::from(N) + 1);
    let delivered = late.len() as u64 + u64::from(ggpo_arrived);
    assert_eq!(dropped, sent - delivered);
    // The model's draws: 40 + uniform 0..10 over every delivered datagram.
    assert!((43.0..47.0).contains(&delay), "{stats}");
}

#[tokio::test(flavor = "multi_thread")]
async fn impaired_streams_keep_order_and_impair_changes_live() {
    let mut hub = Bridge::hub(&["--impair", "*:class=tcp,delay=30,jitter=20"]);
    let mut a = Xlive::join(hub.link, hello(110, ANY_SEAT, 0)).await;
    let mut b = Xlive::join(hub.link, hello(111, ANY_SEAT, 0)).await;
    let bid = a.dial(&mut b, 1).await;
    let t = Instant::now();
    for i in 0..200u32 {
        a.send(Frame::TcpData {
            conn: 1,
            bytes: i.to_le_bytes().to_vec(),
        })
        .await;
    }
    for i in 0..200u32 {
        let f = b.recv_until(|f| matches!(f, Frame::TcpData { .. })).await;
        assert_eq!(
            f,
            Frame::TcpData {
                conn: bid,
                bytes: i.to_le_bytes().to_vec()
            },
            "in order"
        );
        if i == 0 {
            assert!(t.elapsed() >= Duration::from_millis(29), "delayed");
        }
    }
    // Datagrams are not class tcp: on time. Then `!impair` gives them 100 ms.
    a.register().await;
    b.register().await;
    let t = Instant::now();
    a.send_datagram(DatagramKind::Vdp, b.seat, 1000, b"now")
        .await;
    b.recv_datagram(WAIT).await.unwrap();
    assert!(t.elapsed() < Duration::from_millis(25));
    hub.command("!impair *:class=vdp,delay=100");
    tokio::time::sleep(Duration::from_millis(200)).await;
    let t = Instant::now();
    a.send_datagram(DatagramKind::Vdp, b.seat, 1000, b"late")
        .await;
    b.recv_datagram(WAIT).await.unwrap();
    assert!(t.elapsed() >= Duration::from_millis(99));
    hub.leave();
}

#[test]
fn legacy_usage_is_unchanged() {
    for args in [&["--help"][..], &[][..], &["nonsense"][..]] {
        let out = Command::new(BIN).args(args).output().unwrap();
        assert_eq!(out.status.code(), Some(1), "{args:?}");
        assert_eq!(
            String::from_utf8_lossy(&out.stderr),
            "Error: \"usage: sfxt-bridge host <udp_port> | join <node-id|code> <udp_port> | list\"\n",
            "{args:?}"
        );
    }
    let out = Command::new(BIN).arg("hub").output().unwrap();
    assert_eq!(out.status.code(), Some(1));
    assert!(String::from_utf8_lossy(&out.stderr).contains("usage: sfxt-bridge hub --link <port>"));
    let out = Command::new(BIN)
        .args(["hub", "--link", "1", "--impair", "*:loss=x"])
        .output()
        .unwrap();
    assert_eq!(
        out.status.code(),
        Some(1),
        "a bad config is refused at start"
    );
}

/// The legacy forced room still pairs GGPO with `!pair`. It needs the internet (Iroh relays
/// and discovery): `cargo test --release -- --ignored legacy_pair`.
#[tokio::test(flavor = "multi_thread")]
#[ignore = "needs the internet (Iroh relays and discovery)"]
async fn legacy_pair_carries_ggpo() {
    let free = || {
        std::net::UdpSocket::bind((Ipv4Addr::LOCALHOST, 0))
            .unwrap()
            .local_addr()
            .unwrap()
            .port()
    };
    let (host_port, guest_port) = (free(), free());
    let spawn = |args: &[String]| {
        let mut child = Command::new(BIN)
            .args(args)
            .stdin(Stdio::piped())
            .stdout(Stdio::piped())
            .stderr(Stdio::inherit())
            .spawn()
            .unwrap();
        let stdout = child.stdout.take().unwrap();
        let (tx, rx) = std_mpsc::channel::<String>();
        std::thread::spawn(move || {
            for line in BufReader::new(stdout).lines().map_while(Result::ok) {
                let _ = tx.send(line);
            }
        });
        (child, rx)
    };
    let wait = |rx: &std_mpsc::Receiver<String>, prefix: &str| loop {
        let line = rx.recv_timeout(Duration::from_secs(60)).expect(prefix);
        if let Some(rest) = line.strip_prefix(prefix) {
            return rest.to_owned();
        }
    };
    let (mut host, host_out) = spawn(&["host".into(), host_port.to_string()]);
    let ticket = wait(&host_out, "TICKET ");
    let (mut guest, _guest_out) = spawn(&["join".into(), ticket, guest_port.to_string()]);
    wait(&host_out, "JOINED 1");
    {
        use std::io::Write;
        let stdin = host.stdin.as_mut().unwrap();
        writeln!(stdin, "!pair 0 1").unwrap();
        stdin.flush().unwrap();
    }
    let game0 = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).await.unwrap();
    let game1 = UdpSocket::bind((Ipv4Addr::LOCALHOST, 0)).await.unwrap();
    // Each bridge learns its game from the game's first packet, so both keep sending.
    let mut buf = [0u8; 64];
    let mut got = [false; 2];
    for _ in 0..300 {
        game0
            .send_to(b"from 0", (Ipv4Addr::LOCALHOST, host_port))
            .await
            .unwrap();
        game1
            .send_to(b"from 1", (Ipv4Addr::LOCALHOST, guest_port))
            .await
            .unwrap();
        if let Ok(Ok((n, _))) =
            tokio::time::timeout(Duration::from_millis(50), game1.recv_from(&mut buf)).await
        {
            got[1] |= &buf[..n] == b"from 0";
        }
        if let Ok(Ok((n, _))) =
            tokio::time::timeout(Duration::from_millis(50), game0.recv_from(&mut buf)).await
        {
            got[0] |= &buf[..n] == b"from 1";
        }
        if got == [true; 2] {
            break;
        }
    }
    let _ = host.kill();
    let _ = guest.kill();
    assert_eq!(got, [true; 2], "GGPO both ways through the paired room");
}
