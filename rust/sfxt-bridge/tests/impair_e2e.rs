//! The I7 impairment through the real bridges (BUILD_PLAN §3 BR2): a host started with
//! `--impair *:delay=50,jitter=10,loss=3 --seed 7` delays and drops what it sends as the model
//! says, measured at its guest, and both print `STATS` at exit.
mod common;

use std::net::Ipv4Addr;
use std::sync::Arc;
use std::time::{Duration, Instant};

use common::*;
use sfxt_bridge::link::DatagramKind;

#[tokio::test(flavor = "multi_thread")]
async fn delay_jitter_and_loss_as_the_model_says() {
    const N: u32 = 3000;
    let mut room = Room::host(&["--impair", "*:delay=50,jitter=10,loss=3", "--seed", "7"]);
    room.join(&[]);
    let host = seat_xlive(&room.host, 3000, room.bases[0]).await;
    let mut guest = seat_xlive(&room.guests[0], 3001, room.bases[1]).await;
    guest.member(0, true).await;
    host.register().await;
    guest.register().await;
    // One GGPO datagram from the host's sidecar arms 0 -> 1 (it may itself be dropped).
    let s0 = sidecar(room.bases[0] + 9).await;
    let s1 = sidecar(room.bases[1] + 9).await;
    let mut buf = [0u8; 64];
    s0.send_to(b"arm", (Ipv4Addr::LOCALHOST, room.bases[0] + 10 + 1))
        .await
        .unwrap();
    let armed_arrived = tokio::time::timeout(Duration::from_secs(1), s1.recv_from(&mut buf))
        .await
        .is_ok();

    let t0 = Instant::now();
    let guest = Arc::new(guest);
    let reader = {
        let guest = guest.clone();
        tokio::spawn(async move {
            let mut late = Vec::new();
            while let Some((_, p)) = guest.recv_datagram(Duration::from_millis(1000)).await {
                let sent = u64::from_le_bytes(p[4..12].try_into().unwrap());
                late.push((t0.elapsed().as_micros() as u64 - sent) as f64 / 1000.0);
            }
            late
        })
    };
    for n in 0..N {
        let mut p = n.to_le_bytes().to_vec();
        p.extend_from_slice(&(t0.elapsed().as_micros() as u64).to_le_bytes());
        host.send_datagram(DatagramKind::Vdp, 1, 1000, &p).await;
        if n % 4 == 0 {
            tokio::time::sleep(Duration::from_millis(1)).await;
        }
    }
    let late = reader.await.unwrap();
    let loss = 1.0 - late.len() as f64 / f64::from(N);
    assert!((loss - 0.03).abs() <= 0.01, "loss {loss}");
    let mean = late.iter().sum::<f64>() / late.len() as f64;
    assert!((mean - 55.0).abs() <= 5.0, "mean delay {mean} ms");
    assert!(late.iter().all(|&ms| ms >= 49.0), "never early");

    let (sent, dropped, delay) = parse_stats(&room.host.leave());
    // The armed link only: the arming GGPO datagram and the N after it.
    assert_eq!(sent, u64::from(N) + 1);
    let delivered = late.len() as u64 + u64::from(armed_arrived);
    assert_eq!(
        dropped,
        sent - delivered,
        "what the model dropped is all that was lost"
    );
    // The model's own draws: 50 + uniform 0..10.
    assert!((53.0..57.0).contains(&delay), "STATS mean {delay}");
    // The guest impaired nothing, and says so as it goes.
    room.guests[0].wait_line_within(Duration::from_secs(15), |l| l == "MEMBER 0 down");
    let (sent, dropped, _) = parse_stats(&room.guests[0].wait_line(|l| l.starts_with("STATS ")));
    assert_eq!((sent, dropped), (0, 0));
}
