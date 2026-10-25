//! Portable Iroh/QUIC bridge for SFxT GGPO netplay.
//!
//! GGPO only speaks UDP. This tunnels that UDP over an Iroh QUIC connection so two
//! peers can play without a VPN, port forwarding or install: Iroh hole-punches via
//! public relays, and the game only ever talks to loopback.
//!
//!   sfxt-bridge host <udp_port>            prints "TICKET <node-id>", then "CODE XXXX-XXXX-XXXX"
//!                                          (or "CODE-ERROR <reason>"), waits for the peer
//!   sfxt-bridge join <node-id|code> <udp_port>  connects to that host
//!   sfxt-bridge list                       prints the public rooms (rooms.rs), then "END"
//!
//! GGPO points its remote player at 127.0.0.1:<udp_port>; the bridge binds that port,
//! learns the game's own address from the first packet, and forwards each way as an
//! unreliable datagram (preserving UDP semantics, so rollback is not stalled by loss).
//!
//! Room messages ride one reliable QUIC stream on the same connection: each line the
//! sidecar writes to stdin reaches the peer, each line from the peer is printed as
//! "PEER <line>". The joiner opens the stream with an empty line. Stdin lines that start
//! with "!" are for the bridge itself: "!public <version> <name>" lists the room while it
//! waits for its player, "!private" takes it off. Stdin closing ends the bridge.

mod rooms;
mod short;

use std::error::Error;
use std::net::SocketAddr;
use std::sync::{Arc, OnceLock};

use bytes::Bytes;
use iroh::endpoint::presets;
use iroh::{Endpoint, EndpointId};
use tokio::io::{AsyncBufReadExt, BufReader};
use tokio::net::UdpSocket;
use tokio::sync::{Mutex, Notify, mpsc};

const ALPN: &[u8] = b"sfxt/ggpo/0";

#[tokio::main]
async fn main() -> Result<(), Box<dyn Error>> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.first().map(String::as_str) == Some("list") {
        for line in rooms::list().await.ok_or("room list unavailable")? {
            println!("{line}");
        }
        println!("END");
        return Ok(());
    }
    let endpoint = Endpoint::builder(presets::N0)
        .alpns(vec![ALPN.to_vec()])
        .bind()
        .await?;
    let _ = endpoint.online().await;
    let (room_lines, mut room_rx) = mpsc::unbounded_channel();
    let code = Arc::new(OnceLock::new());
    let full = Arc::new(Notify::new());
    tokio::spawn(control(room_lines, code.clone(), full.clone()));

    let (connection, udp_port) = match args.first().map(String::as_str) {
        Some("host") => {
            let port: u16 = args.get(1).ok_or("usage: host <udp_port>")?.parse()?;
            // The sidecar reads this line to show/share the ticket.
            println!("TICKET {}", endpoint.id());
            use std::io::Write;
            std::io::stdout().flush().ok();
            tokio::spawn(short_code(endpoint.id().to_string(), code));
            let incoming = endpoint.accept().await.ok_or("accept failed")?;
            (incoming.await?, port)
        }
        Some("join") => {
            let target = args.get(1).ok_or("usage: join <node-id|code> <udp_port>")?;
            let port: u16 = args.get(2).ok_or("usage: join <node-id|code> <udp_port>")?.parse()?;
            (endpoint.connect(resolve(target).await?, ALPN).await?, port)
        }
        _ => return Err("usage: sfxt-bridge host <udp_port> | join <node-id|code> <udp_port> | list".into()),
    };
    eprintln!("sfxt-bridge: connected");
    full.notify_one();

    let (mut send, recv) = if args[0] == "host" {
        connection.accept_bi().await?
    } else {
        let (mut send, recv) = connection.open_bi().await?;
        send.write_all(b"\n").await?;
        (send, recv)
    };
    // stdin -> peer
    let lines_up = tokio::spawn(async move {
        while let Some(line) = room_rx.recv().await {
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

/// A ticket as given, or the ticket a short code stands for.
async fn resolve(target: &str) -> Result<EndpointId, Box<dyn Error>> {
    let target = target.trim();
    if let Ok(node) = target.parse() {
        return Ok(node);
    }
    let ticket = match short::parse(target) {
        Some(code) => short::resolve(code).await,
        None => Err(short::ShortError::Malformed),
    };
    let ticket = ticket.map_err(|error| {
        println!("CODE-ERROR {}", error.reason());
        error.reason()
    })?;
    eprintln!("sfxt-bridge: code resolves to {ticket}");
    Ok(ticket.parse()?)
}

/// Host: a random short code for the ticket, stored again every RENEW while it hosts.
async fn short_code(ticket: String, slot: Arc<OnceLock<String>>) {
    let code = short::random_code();
    let keys = match short::derive(code.clone()).await {
        Ok(keys) => keys,
        Err(error) => return println!("CODE-ERROR {}", error.reason()),
    };
    loop {
        match short::publish(&keys, &ticket).await {
            Ok(()) if slot.set(code.clone()).is_ok() => println!("CODE {}", short::display_code(&code)),
            Err(error) if slot.get().is_none() => return println!("CODE-ERROR {}", error.reason()),
            _ => {}
        }
        tokio::time::sleep(short::RENEW).await;
    }
}

/// Reads stdin from the start: room lines wait in `room` for the peer, "!" lines list the
/// room (rooms.rs) until its player is in (`full`). Stdin closing (the sidecar left) takes
/// the room off the list and ends the bridge.
async fn control(room: mpsc::UnboundedSender<String>, code: Arc<OnceLock<String>>, full: Arc<Notify>) {
    let mut stdin = BufReader::new(tokio::io::stdin()).lines();
    let token = format!("{:032x}", rand::random::<u128>());
    // Each second: list the room as soon as its code is there, then refresh it every REFRESH.
    let mut tick = tokio::time::interval(std::time::Duration::from_secs(1));
    let mut posted = tokio::time::Instant::now();
    let (mut public, mut listed, mut is_full) = (None::<String>, false, false);
    loop {
        tokio::select! {
            line = stdin.next_line() => match line {
                Ok(Some(line)) => match line.strip_prefix('!') {
                    Some(control) => public = control.strip_prefix("public ").map(str::to_owned),
                    None => {
                        let _ = room.send(line);
                        continue;
                    }
                },
                _ => break,
            },
            _ = tick.tick() => {}
            _ = full.notified(), if !is_full => is_full = true,
        }
        match (code.get(), public.as_deref().filter(|_| !is_full)) {
            (Some(code), Some(about)) if !listed || posted.elapsed() >= rooms::REFRESH => {
                listed |= rooms::post(code, &token, about).await;
                posted = tokio::time::Instant::now();
            }
            (Some(code), None) if listed => {
                rooms::delete(code, &token).await;
                listed = false;
            }
            _ => {}
        }
    }
    if let (Some(code), true) = (code.get(), listed) {
        rooms::delete(code, &token).await;
    }
    std::process::exit(0);
}
