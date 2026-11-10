//! The legacy bridge's command line and its `!pair` forced room, kept apart from the hub tests
//! so that R5 (which retires the `!pair` path) deletes this one file.
use std::io::{BufRead, BufReader};
use std::net::Ipv4Addr;
use std::process::{Command, Stdio};
use std::sync::mpsc as std_mpsc;
use std::time::Duration;

use tokio::net::UdpSocket;

const BIN: &str = env!("CARGO_BIN_EXE_sfxt-bridge");
/// tests/common's NO_SHORT_SERVICE (this file does not use tests/common).
const NO_SHORT_SERVICE: &str = "http://127.0.0.1:9/s/v1/";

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
        // The legacy host always stores a code: keep it out of the real service.
        let mut child = Command::new(BIN)
            .args(args)
            .env("SFXT_SHORT_SERVICE", NO_SHORT_SERVICE)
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
