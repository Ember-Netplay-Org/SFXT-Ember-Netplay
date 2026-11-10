//! The round trip between members through the real (impaired) path (DELAY, `probe.rs`): the
//! QUIC hops on this PC are 0-1 ms, so only the probes see the impairment. Each bridge prints
//! `RTT <seat> <ms>` (I5) and gives its xlive that round trip in MEMBER (I2); a relayed
//! guest-to-guest pair is measured end to end; an impairment set late (`!impair`) is seen
//! within a few seconds.
mod common;

use std::time::Duration;

use common::*;
use sfxt_bridge::link::Frame;

/// The ms of an `RTT <seat> <ms>` line for that seat.
fn rtt_of(line: &str, seat: u8) -> Option<u16> {
    let rest = line.strip_prefix(&format!("RTT {seat} "))?;
    rest.parse().ok()
}

/// The first RTT line for `seat` from this bridge whose ms is in `range`, among the lines
/// after the ones it has already seen.
fn wait_rtt(bridge: &mut Bridge, seat: u8, range: std::ops::RangeInclusive<u16>) -> u16 {
    bridge.seen.clear();
    let line = bridge.wait_line_within(Duration::from_secs(10), |l| {
        rtt_of(l, seat).is_some_and(|ms| range.contains(&ms))
    });
    rtt_of(&line, seat).unwrap()
}

/// The next MEMBER up for `seat` whose rtt is in `range`.
async fn member_rtt(x: &mut Xlive, seat: u8, range: std::ops::RangeInclusive<u16>) -> u16 {
    let frame = tokio::time::timeout(
        Duration::from_secs(10),
        x.recv_until(
            |f| matches!(f, Frame::Member(m) if m.seat == seat && m.up && range.contains(&m.rtt_ms)),
        ),
    )
    .await
    .unwrap_or_else(|_| panic!("no MEMBER {seat} with an rtt in {range:?}"));
    let Frame::Member(m) = frame else {
        unreachable!()
    };
    m.rtt_ms
}

#[tokio::test(flavor = "multi_thread")]
async fn round_trip_crosses_both_impairments_and_follows_a_late_one() {
    // The host delays what it sends by 40-50 ms, the first guest by 60, the second not at all.
    let mut room = Room::host(&["--impair", "*:delay=40,jitter=10", "--seed", "3"]);
    room.join(&["--impair", "*:delay=60", "--seed", "4"]);
    room.join(&[]);
    let mut host = seat_xlive(&room.host, 4000, room.bases[0]).await;
    let mut one = seat_xlive(&room.guests[0], 4001, room.bases[1]).await;
    let mut two = seat_xlive(&room.guests[1], 4002, room.bases[2]).await;
    let (s1, s2) = (one.seat, two.seat);

    // Host <-> guest one: 40..50 one way, 60 back (plus a few ms of timers and loopback).
    let near = 99..=120;
    let ms = wait_rtt(&mut room.host, s1, near.clone());
    println!("host -> seat {s1}: RTT {ms} ms");
    let ms = wait_rtt(&mut room.guests[0], 0, near.clone());
    println!("seat {s1} -> host: RTT {ms} ms");
    // Both xlives are told it in MEMBER, not the 0-1 ms of the QUIC hops.
    member_rtt(&mut host, s1, near.clone()).await;
    member_rtt(&mut one, 0, near.clone()).await;
    // Guest one <-> guest two, relayed by the host: 60 one way, 0 back.
    let relayed = 59..=75;
    let ms = wait_rtt(&mut room.guests[0], s2, relayed.clone());
    println!("seat {s1} -> seat {s2}: RTT {ms} ms");
    wait_rtt(&mut room.guests[1], s1, relayed.clone());
    member_rtt(&mut two, s1, relayed).await;
    // Guest two <-> host: 40..50 from the host only.
    wait_rtt(&mut room.guests[1], 0, 39..=60);

    // The host's impairment grows mid-room: its round trips follow within the window.
    room.host.command("!impair *:delay=150");
    let far = 209..=225;
    let ms = wait_rtt(&mut room.host, s1, far.clone());
    println!("after !impair: host -> seat {s1}: RTT {ms} ms");
    wait_rtt(&mut room.guests[0], 0, far.clone());
    member_rtt(&mut one, 0, far).await;
    wait_rtt(&mut room.guests[1], 0, 149..=160);

    // Probes are not the game's traffic: STATS counts none of them (no xlive sent a datagram,
    // so no delay was drawn for one either).
    let (sent, dropped, mean) = parse_stats(&room.host.leave());
    assert_eq!((sent, dropped, mean), (0, 0, 0.0));
}

#[tokio::test(flavor = "multi_thread")]
async fn the_hub_tells_the_round_trip_through_its_impairment() {
    // Every leg leaves the hub 30 ms late, seat 1's to seat 0 another 50 (one way from seat 1).
    let hub = Bridge::hub(&["--impair", "*:delay=30;0:delay=80", "--seed", "5"]);
    let mut zero = Xlive::join(hub.link, hello(4100, 0, free_base())).await;
    let mut one = Xlive::join(hub.link, hello(4101, 1, free_base())).await;
    // 30 there, 80 back: each one sees 110, not the loopback's 0.
    member_rtt(&mut zero, 1, 109..=125).await;
    member_rtt(&mut one, 0, 109..=125).await;
}
