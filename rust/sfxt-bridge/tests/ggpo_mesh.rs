//! GGPO over the bridges (BUILD_PLAN §2 I4, §3 BR2): with 4 members, what sidecar i sends to
//! its port `B_i+10+j` arrives at sidecar j's `B_j+9` from `B_j+10+i`, for every ordered pair,
//! through the host or not; and a datagram above the QUIC datagram size still arrives (on a
//! uni stream).
mod common;

use std::net::{Ipv4Addr, SocketAddr};
use std::time::Duration;

use common::*;
use sfxt_bridge::link::DatagramKind;

#[tokio::test(flavor = "multi_thread")]
async fn ggpo_ports_deliver_both_ways_with_the_right_source() {
    const N: usize = 4;
    let mut room = Room::host(&[]);
    for _ in 1..N {
        room.join(&[]);
    }
    let mut xlives = Vec::new();
    for i in 0..N {
        let base = room.bases[i];
        let x = seat_xlive(room.bridge(i), 2000 + i as u64, base).await;
        assert_eq!(usize::from(x.seat), i);
        xlives.push(x);
    }
    // Each bridge binds a port per remote seat once it hears of it.
    for (i, x) in xlives.iter_mut().enumerate() {
        for s in (0..N as u8).filter(|&s| usize::from(s) != i) {
            x.member(s, true).await;
        }
    }
    let mut sidecars = Vec::new();
    for &b in &room.bases {
        sidecars.push(sidecar(b + 9).await);
    }
    for i in 0..N {
        for j in (0..N).filter(|&j| j != i) {
            let payload = format!("ggpo {i}->{j}");
            let to = room.bases[i] + 10 + j as u16;
            let src = ggpo_hop(&sidecars[i], to, &sidecars[j], payload.as_bytes()).await;
            let want = room.bases[j] + 10 + i as u16;
            assert_eq!(
                src,
                SocketAddr::from((Ipv4Addr::LOCALHOST, want)),
                "{i} -> {j}"
            );
        }
    }

    // Above max_datagram_size (about 1.2-1.4 kB here): GGPO from guest 2 to guest 3, and a
    // VDP datagram from guest 1 to the host, both relayed or not, arrive whole.
    let big: Vec<u8> = (0..4000u32).map(|i| (i * 7) as u8).collect();
    let src = ggpo_hop(&sidecars[2], room.bases[2] + 10 + 3, &sidecars[3], &big).await;
    assert_eq!(src.port(), room.bases[3] + 10 + 2);
    xlives[0].register().await;
    xlives[1].register().await;
    let mut got = None;
    for _ in 0..20 {
        xlives[1]
            .send_datagram(DatagramKind::Vdp, 0, 1000, &big)
            .await;
        got = xlives[0].recv_datagram(Duration::from_millis(250)).await;
        if got.is_some() {
            break;
        }
    }
    let (h, payload) = got.expect("a 4000 B VDP datagram arrives");
    assert_eq!(
        (h.kind, h.seat, payload.len()),
        (DatagramKind::Vdp, 1, big.len())
    );
    assert!(payload == big);
}
