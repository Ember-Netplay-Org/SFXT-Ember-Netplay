//! `sfxt-bridge host|join --base --local` end to end (BUILD_PLAN §3 BR2): a host and its
//! guests on this PC over QUIC with no relays, each with a fake xlive (tests/common). Seats and
//! FULL, TCP and VDP between every ordered pair through the host, a leave and a rejoin, and the
//! host leaving.
mod common;

use std::collections::HashMap;
use std::sync::Arc;
use std::time::{Duration, Instant};

use common::*;
use sfxt_bridge::link::{
    DatagramKind, DenyReason, Frame, FrameReader, TcpSignal, ALL_OTHERS, ANY_SEAT, MAX_TCP_CHUNK,
    RTT_UNKNOWN,
};
use sfxt_bridge::seat;
use tokio::io::AsyncWriteExt;
use tokio::net::tcp::OwnedReadHalf;
use tokio::sync::RwLock;

/// The latency test runs alone (write), the others side by side (read): starting a room of
/// eight bridges next to it would measure the CPU, not the bridges.
static TIMING: RwLock<()> = RwLock::const_new(());

/// A room of `n` members (host first), each with its seated xlive, seats 0..n in order.
async fn room(n: usize, host_extra: &[&str]) -> (Room, Vec<Xlive>) {
    let mut room = Room::host(host_extra);
    let mut xlives = vec![seat_xlive(&room.host, 1000, room.bases[0]).await];
    for i in 1..n {
        let g = room.join(&[]);
        let x = seat_xlive(&room.guests[g], 1000 + i as u64, room.bases[i]).await;
        xlives.push(x);
    }
    for (i, x) in xlives.iter().enumerate() {
        assert_eq!((x.seat, x.gen), (i as u8, 1), "seats by join order");
    }
    // Everyone has heard of everyone before the test starts.
    for x in xlives.iter_mut() {
        for s in 0..n as u8 {
            let m = x.member(s, true).await;
            assert_ne!(m.rtt_ms, RTT_UNKNOWN);
            // Every member's address, as the host computed it, at every member.
            assert_eq!(m.xnaddr, seat::xnaddr(s, 1, &x.nonce));
        }
    }
    (room, xlives)
}

#[tokio::test(flavor = "multi_thread")]
async fn six_seats_then_full_at_the_seventh() {
    let _shared = TIMING.read().await;
    let (mut room, xlives) = room(6, &[]).await;
    let nonce = xlives[0].nonce;
    assert!(xlives.iter().all(|x| x.nonce == nonce), "one room nonce");

    room.host.wait_line(|l| l == "MEMBER 5 up x1005");
    room.guests[4].wait_line(|l| l == "SEAT 5 1");
    room.guests[0].wait_line(|l| l == "MEMBER 5 up x1005");

    let g = room.join(&[]);
    let link = room.guests[g].link;
    assert_eq!(
        denied(link, hello(1006, ANY_SEAT, 0)).await,
        DenyReason::Full
    );
    room.guests[g].wait_line(|l| l == "FULL");
    assert!(room.guests[g].exits_within(WAIT), "a full guest goes");
    // A duplicate XUID is refused too, by the host, through a guest (checked before FULL).
    let g = room.join(&[]);
    let link = room.guests[g].link;
    assert_eq!(
        denied(link, hello(1001, ANY_SEAT, 0)).await,
        DenyReason::DuplicateXuid
    );
}

fn pattern(src: u8, dst: u8, n: usize) -> Vec<u8> {
    let seed = u32::from(src) << 8 | u32::from(dst);
    (0..n as u32)
        .map(|i| (i.wrapping_mul(2654435761) ^ seed) as u8)
        .collect()
}

/// Reads TCP frames until `fins` connections have ended; the bytes of each, and the reader.
async fn drain(
    mut reader: FrameReader<OwnedReadHalf>,
    fins: usize,
) -> (FrameReader<OwnedReadHalf>, HashMap<u32, Vec<u8>>) {
    let mut got: HashMap<u32, Vec<u8>> = HashMap::new();
    let mut ended = 0;
    while ended < fins {
        match next(&mut reader).await {
            Frame::TcpData { conn, bytes } => got.entry(conn).or_default().extend(bytes),
            Frame::Tcp(TcpSignal::Fin, _) => ended += 1,
            Frame::Member(_) => {}
            other => panic!("{other:?}"),
        }
    }
    (reader, got)
}

#[tokio::test(flavor = "multi_thread")]
async fn every_ordered_pair_exchanges_tcp_then_vdp() {
    let _alone = TIMING.write().await;
    const N: usize = 4;
    const BYTES: usize = 1 << 20;
    let (_room, mut xlives) = room(N, &[]).await;

    // TCP: a dials b for every ordered pair; at b, which id came from whom.
    let mut outgoing: Vec<Vec<(u32, u8)>> = vec![Vec::new(); N];
    let mut incoming: Vec<HashMap<u32, u8>> = vec![HashMap::new(); N];
    for a in 0..N {
        for b in 0..N {
            if a == b {
                continue;
            }
            let conn = 1 + (a * N + b) as u32;
            let (xa, xb) = if a < b {
                let (l, r) = xlives.split_at_mut(b);
                (&mut l[a], &mut r[0])
            } else {
                let (l, r) = xlives.split_at_mut(a);
                (&mut r[0], &mut l[b])
            };
            let bid = xa.dial(xb, conn).await;
            outgoing[a].push((conn, b as u8));
            incoming[b].insert(bid, a as u8);
        }
    }
    let mut readers = Vec::new();
    let mut writers = Vec::new();
    for x in xlives {
        let Xlive {
            reader,
            mut writer,
            udp,
            link,
            seat,
            gen,
            nonce,
        } = x;
        readers.push(tokio::spawn(drain(reader, N - 1)));
        let out = outgoing[usize::from(seat)].clone();
        let writer_task = tokio::spawn(async move {
            for (conn, dst) in out {
                for chunk in pattern(seat, dst, BYTES).chunks(MAX_TCP_CHUNK) {
                    let frame = Frame::TcpData {
                        conn,
                        bytes: chunk.to_vec(),
                    };
                    let bytes = frame
                        .encode(sfxt_bridge::link::Direction::ToBridge)
                        .unwrap();
                    writer.write_all(&bytes).await.unwrap();
                }
                let fin = Frame::Tcp(TcpSignal::Fin, conn)
                    .encode(sfxt_bridge::link::Direction::ToBridge)
                    .unwrap();
                writer.write_all(&fin).await.unwrap();
            }
            writer
        });
        writers.push((writer_task, udp, link, seat, gen, nonce));
    }
    let mut members = Vec::new();
    for (b, (reader, rest)) in readers.into_iter().zip(writers).enumerate() {
        let (reader, got) = tokio::time::timeout(Duration::from_secs(60), reader)
            .await
            .expect("1 MiB from every other member in time")
            .unwrap();
        let (writer_task, udp, link, seat, gen, nonce) = rest;
        let x = Xlive {
            reader,
            writer: writer_task.await.unwrap(),
            udp,
            link,
            seat,
            gen,
            nonce,
        };
        x.register().await;
        members.push(Arc::new(x));
        assert_eq!(got.len(), N - 1);
        for (conn, bytes) in got {
            let a = incoming[b][&conn];
            assert!(
                bytes == pattern(a, b as u8, BYTES),
                "{a} -> {b}: 1 MiB in order, byte for byte"
            );
        }
    }

    // VDP: 60 a second from every member to all others for 10 s, every datagram delivered.
    // The added latency is a property of an idle PC; this one is shared (other builds can
    // hold every core), so a slow round is run again, up to three, and one must meet the bar.
    let mut p99s = Vec::new();
    for _ in 0..3 {
        let (p50, p99) = vdp_round(&members).await;
        eprintln!("VDP added latency: p50 {p50} ms, p99 {p99} ms");
        p99s.push(p99);
        if p99 <= 5.0 {
            return;
        }
    }
    panic!("p99 added latency above 5 ms in every round: {p99s:?} ms");
}

/// One VDP round of `every_ordered_pair_exchanges_tcp_then_vdp`: every datagram arrives, from the right seat, byte
/// for byte; the added latency's p50 and p99 in ms.
async fn vdp_round(members: &[Arc<Xlive>]) -> (f64, f64) {
    const N: usize = 4;
    const RATE: u32 = 60;
    const SECONDS: u32 = 10;
    let total = RATE * SECONDS;
    let t0 = Instant::now();
    let mut senders = Vec::new();
    for x in members {
        let x = x.clone();
        senders.push(tokio::spawn(async move {
            let mut tick = tokio::time::interval(Duration::from_secs(1) / RATE);
            for n in 0..total {
                tick.tick().await;
                let mut p = vec![x.seat];
                p.extend_from_slice(&n.to_le_bytes());
                p.extend_from_slice(&(t0.elapsed().as_micros() as u64).to_le_bytes());
                p.resize(100, 0xEE);
                x.send_datagram(DatagramKind::Vdp, ALL_OTHERS, 1000, &p)
                    .await;
            }
        }));
    }
    let mut receivers = Vec::new();
    for x in members {
        let x = x.clone();
        receivers.push(tokio::spawn(async move {
            let mut count = [0u32; N];
            let mut latency_us = Vec::new();
            while count.iter().sum::<u32>() < (N as u32 - 1) * total {
                let Some((h, p)) = x.recv_datagram(Duration::from_secs(2)).await else {
                    break;
                };
                let now = t0.elapsed().as_micros() as u64;
                assert_eq!(h.kind, DatagramKind::Vdp);
                assert_eq!((h.src_port, h.dst_port), (1000, 1000));
                assert_eq!(p[0], h.seat, "the source seat is right");
                assert_eq!(p.len(), 100);
                let sent = u64::from_le_bytes(p[5..13].try_into().unwrap());
                count[usize::from(h.seat)] += 1;
                latency_us.push(now - sent);
            }
            (x.seat, count, latency_us)
        }));
    }
    for s in senders {
        s.await.unwrap();
    }
    let mut all = Vec::new();
    for r in receivers {
        let (seat, count, latency) = r.await.unwrap();
        for src in 0..N as u8 {
            if src == seat {
                continue;
            }
            let got = f64::from(count[usize::from(src)]) / f64::from(total);
            assert!(got >= 0.999, "{src} -> {seat}: {got} of the VDP");
        }
        all.extend(latency);
    }
    all.sort_unstable();
    let at = |q: usize| all[all.len() * q / 100] as f64 / 1000.0;
    (at(50), at(99))
}

#[tokio::test(flavor = "multi_thread")]
async fn leave_and_rejoin_with_a_new_generation() {
    let _shared = TIMING.read().await;
    let (mut room, mut xlives) = room(3, &[]).await;
    // Lines and sessions go through the host to everyone.
    xlives[1]
        .send(Frame::Line {
            seat: ALL_OTHERS,
            text: b"bslots 1 3".to_vec(),
        })
        .await;
    for i in [0, 2] {
        let line = xlives[i]
            .recv_until(|f| matches!(f, Frame::Line { .. }))
            .await;
        assert_eq!(
            line,
            Frame::Line {
                seat: 1,
                text: b"bslots 1 3".to_vec()
            }
        );
    }
    // Guest 1 dials guest 2 through the host; guest 2's bridge then leaves: RESET, MEMBER
    // down, and its seat comes back with generation 2 for the next guest.
    let (l, r) = xlives.split_at_mut(2);
    l[1].dial(&mut r[0], 9).await;
    let stats = room.guests[1].leave();
    assert_eq!(parse_stats(&stats).0, 0, "nothing impaired, nothing armed");
    let tcp = |f: &Frame| matches!(f, Frame::Tcp(..));
    assert_eq!(
        xlives[1].recv_until(tcp).await,
        Frame::Tcp(TcpSignal::Reset, 9)
    );
    for i in [0, 1] {
        let down = xlives[i].member(2, false).await;
        assert_eq!((down.gen, down.rtt_ms), (1, RTT_UNKNOWN));
    }
    room.host.wait_line(|l| l == "MEMBER 2 down");
    room.guests[0].wait_line(|l| l == "MEMBER 2 down");
    xlives.pop();
    let g = room.join(&[]);
    let x = seat_xlive(&room.guests[g], 1102, room.bases[3]).await;
    assert_eq!((x.seat, x.gen), (2, 2));
    assert_eq!(xlives[0].member(2, true).await.ina, seat::in_addr(2, 2));

    // Guest 1's xlive goes and comes back on the same bridge: a new generation too.
    let x1 = xlives.remove(1);
    drop(x1);
    xlives[0].member(1, false).await;
    let again = seat_xlive(&room.guests[0], 1101, room.bases[1]).await;
    assert_eq!((again.seat, again.gen), (1, 2));
    xlives[0].member(1, true).await;
}

#[tokio::test(flavor = "multi_thread")]
async fn the_host_leaving_ends_every_guest() {
    let _shared = TIMING.read().await;
    let (mut room, mut xlives) = room(3, &[]).await;
    let t = Instant::now();
    let stats = room.host.leave();
    parse_stats(&stats);
    for g in room.guests.iter_mut() {
        g.wait_line_within(Duration::from_secs(15), |l| l == "MEMBER 0 down");
        assert!(
            g.exits_within(Duration::from_secs(15)),
            "a guest without its host goes"
        );
        let stats = g.wait_line(|l| l.starts_with("STATS "));
        parse_stats(&stats);
    }
    assert!(t.elapsed() < Duration::from_secs(15));
    // The xlives heard it: the host is down, then the link ends.
    for x in xlives.iter_mut().skip(1) {
        x.member(0, false).await;
        closed(&mut x.reader).await;
    }
}

#[tokio::test(flavor = "multi_thread")]
async fn a_killed_host_ends_every_guest_too() {
    let _shared = TIMING.read().await;
    let (mut room, _xlives) = room(2, &[]).await;
    let t = Instant::now();
    room.host.kill();
    let g = &mut room.guests[0];
    g.wait_line_within(Duration::from_secs(15), |l| l == "MEMBER 0 down");
    assert!(
        g.exits_within(Duration::from_secs(15) - t.elapsed()),
        "within 15 s"
    );
    parse_stats(&g.wait_line(|l| l.starts_with("STATS ")));
}

/// The star over real Iroh: a host and three guests, the last joining by the short code when
/// the host got one. Run by `scripts/tests/bridge-star-public.ps1`, which sets
/// `SFXT_TEST_ROUTE` (public: relays and hole punching; relay: relays only).
#[tokio::test(flavor = "multi_thread")]
#[ignore = "needs the internet (Iroh relays and discovery): scripts/tests/bridge-star-public.ps1"]
async fn public_star() {
    let _shared = TIMING.read().await;
    assert!(
        !local_route(),
        "set SFXT_TEST_ROUTE=public|relay (bridge-star-public.ps1)"
    );
    let mut room = Room::host_with_real_codes(&[]);
    let code = room
        .host
        .wait_line_within(BRIDGE_UP, |l| l.starts_with("CODE"));
    room.join(&[]);
    room.join(&[]);
    match code.strip_prefix("CODE ") {
        Some(code) => room.join_by(code, &[]),
        None => {
            eprintln!("no short code ({code}): the last guest joins by ticket");
            room.join(&[])
        }
    };
    let mut xlives = Vec::new();
    for i in 0..4 {
        let base = room.bases[i];
        xlives.push(seat_xlive(room.bridge(i), 4000 + i as u64, base).await);
    }
    for x in xlives.iter_mut() {
        for s in 0..4 {
            let m = x.member(s, true).await;
            assert_ne!(m.rtt_ms, RTT_UNKNOWN);
        }
    }
    // A line from guest 3 reaches everyone.
    xlives[3]
        .send(Frame::Line {
            seat: ALL_OTHERS,
            text: b"hello".to_vec(),
        })
        .await;
    for x in xlives.iter_mut().take(3) {
        let line = x.recv_until(|f| matches!(f, Frame::Line { .. })).await;
        assert_eq!(
            line,
            Frame::Line {
                seat: 3,
                text: b"hello".to_vec()
            }
        );
    }
    // Guest 1 to guest 2 through the host: 256 KiB in order.
    let (l, r) = xlives.split_at_mut(2);
    let bid = l[1].dial(&mut r[0], 1).await;
    let bytes = pattern(1, 2, 256 << 10);
    for chunk in bytes.chunks(MAX_TCP_CHUNK) {
        l[1].send(Frame::TcpData {
            conn: 1,
            bytes: chunk.to_vec(),
        })
        .await;
    }
    l[1].send(Frame::Tcp(TcpSignal::Fin, 1)).await;
    let mut got = Vec::new();
    loop {
        match r[0].recv().await {
            Frame::TcpData { conn, bytes } if conn == bid => got.extend(bytes),
            Frame::Tcp(TcpSignal::Fin, c) if c == bid => break,
            Frame::Member(_) => {}
            other => panic!("{other:?}"),
        }
    }
    assert!(got == bytes, "1 -> 2 in order, byte for byte");
    // VDP from each member to all others; over the internet most arrive.
    for x in &xlives {
        x.register().await;
    }
    for round in 0..50u8 {
        for x in &xlives {
            x.send_datagram(DatagramKind::Vdp, ALL_OTHERS, 1000, &[x.seat, round])
                .await;
        }
        tokio::time::sleep(Duration::from_millis(20)).await;
    }
    for x in &xlives {
        let mut count = [0u32; 4];
        while let Some((h, p)) = x.recv_datagram(Duration::from_secs(2)).await {
            assert_eq!(p[0], h.seat);
            count[usize::from(h.seat)] += 1;
        }
        for src in (0..4u8).filter(|&s| s != x.seat) {
            assert!(
                count[usize::from(src)] >= 45,
                "{src} -> {}: {count:?} of 50",
                x.seat
            );
        }
    }
    // GGPO from guest 1 to guest 3 comes from guest 3's port for seat 1.
    let s1 = sidecar(room.bases[1] + 9).await;
    let s3 = sidecar(room.bases[3] + 9).await;
    let src = ggpo_hop_within(&s1, room.bases[1] + 10 + 3, &s3, b"ggpo", BRIDGE_UP).await;
    assert_eq!(src.port(), room.bases[3] + 10 + 1);
    // The host leaving ends the room.
    room.host.leave();
    for g in room.guests.iter_mut() {
        g.wait_line_within(Duration::from_secs(15), |l| l == "MEMBER 0 down");
        assert!(g.exits_within(Duration::from_secs(15)));
    }
}
