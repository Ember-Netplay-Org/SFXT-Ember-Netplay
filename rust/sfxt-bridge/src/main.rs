//! Portable Iroh/QUIC bridge for SFxT GGPO netplay.
//!
//! GGPO only speaks UDP. This tunnels that UDP over an Iroh QUIC connection so two
//! peers can play without a VPN, port forwarding or install: Iroh hole-punches via
//! public relays, and the game only ever talks to loopback.
//!
//!   sfxt-bridge host <udp_port>            prints "TICKET <node-id>", waits for the peer
//!   sfxt-bridge join <node-id> <udp_port>  connects to that host
//!
//! GGPO points its remote player at 127.0.0.1:<udp_port>; the bridge binds that port,
//! learns the game's own address from the first packet, and forwards each way as an
//! unreliable datagram (preserving UDP semantics, so rollback is not stalled by loss).
//!
//! Room messages ride one reliable QUIC stream on the same connection: each line the
//! sidecar writes to stdin reaches the peer, each line from the peer is printed as
//! "PEER <line>". The joiner opens the stream with an empty line.

use std::error::Error;
use std::net::SocketAddr;
use std::sync::Arc;

use bytes::Bytes;
use iroh::endpoint::presets;
use iroh::{Endpoint, EndpointId};
use tokio::io::{AsyncBufReadExt, BufReader};
use tokio::net::UdpSocket;
use tokio::sync::Mutex;

const ALPN: &[u8] = b"sfxt/ggpo/0";

#[tokio::main]
async fn main() -> Result<(), Box<dyn Error>> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let endpoint = Endpoint::builder(presets::N0)
        .alpns(vec![ALPN.to_vec()])
        .bind()
        .await?;
    let _ = endpoint.online().await;

    let (connection, udp_port) = match args.first().map(String::as_str) {
        Some("host") => {
            let port: u16 = args.get(1).ok_or("usage: host <udp_port>")?.parse()?;
            // The sidecar reads this line to show/share the ticket.
            println!("TICKET {}", endpoint.id());
            use std::io::Write;
            std::io::stdout().flush().ok();
            let incoming = endpoint.accept().await.ok_or("accept failed")?;
            (incoming.await?, port)
        }
        Some("join") => {
            let node: EndpointId = args.get(1).ok_or("usage: join <node-id> <udp_port>")?.parse()?;
            let port: u16 = args.get(2).ok_or("usage: join <node-id> <udp_port>")?.parse()?;
            (endpoint.connect(node, ALPN).await?, port)
        }
        _ => return Err("usage: sfxt-bridge host <udp_port> | join <node-id> <udp_port>".into()),
    };
    eprintln!("sfxt-bridge: connected");

    let (mut send, recv) = if args[0] == "host" {
        connection.accept_bi().await?
    } else {
        let (mut send, recv) = connection.open_bi().await?;
        send.write_all(b"\n").await?;
        (send, recv)
    };
    // stdin -> peer
    let lines_up = tokio::spawn(async move {
        let mut stdin = BufReader::new(tokio::io::stdin()).lines();
        while let Ok(Some(line)) = stdin.next_line().await {
            if send.write_all(format!("{line}\n").as_bytes()).await.is_err() {
                break;
            }
        }
    });
    // peer -> stdout
    let lines_down = tokio::spawn(async move {
        let mut peer = BufReader::new(recv).lines();
        while let Ok(Some(line)) = peer.next_line().await {
            if !line.is_empty() {
                println!("PEER {line}");
                use std::io::Write;
                std::io::stdout().flush().ok();
            }
        }
    });

    let udp = Arc::new(UdpSocket::bind(("127.0.0.1", udp_port)).await?);
    // The game's own loopback address, learned from the first packet it sends.
    let game_addr: Arc<Mutex<Option<SocketAddr>>> = Arc::new(Mutex::new(None));

    // UDP (GGPO) -> QUIC
    let up = {
        let udp = udp.clone();
        let connection = connection.clone();
        let game_addr = game_addr.clone();
        tokio::spawn(async move {
            let mut buf = vec![0u8; 2048];
            while let Ok((n, from)) = udp.recv_from(&mut buf).await {
                *game_addr.lock().await = Some(from);
                if connection.send_datagram(Bytes::copy_from_slice(&buf[..n])).is_err() {
                    break;
                }
            }
        })
    };

    // QUIC -> UDP (GGPO)
    let down = tokio::spawn(async move {
        while let Ok(data) = connection.read_datagram().await {
            if let Some(addr) = *game_addr.lock().await {
                let _ = udp.send_to(&data, addr).await;
            }
        }
    });

    let _ = tokio::try_join!(up, down, lines_up, lines_down);
    Ok(())
}
