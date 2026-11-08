//! Portable Iroh/QUIC bridge for SFxT GGPO netplay.
//!
//! GGPO only speaks UDP. This tunnels that UDP over Iroh QUIC connections so players can
//! play without a VPN, port forwarding or install: Iroh hole-punches via public relays, and
//! the game only ever talks to loopback.
//!
//!   sfxt-bridge host <udp_port>            prints "TICKET <node-id>", then "CODE XXXX-XXXX-XXXX"
//!                                          (or "CODE-ERROR <reason>"), takes up to MAX_GUESTS
//!   sfxt-bridge join <node-id|code> <udp_port>  connects to that host ("FULL": it has no seat)
//!   sfxt-bridge list                       prints the public rooms (rooms.rs), then "END"
//!
//! The room is a star: every guest connects to the host only. GGPO points its remote player
//! at 127.0.0.1:<udp_port>; the bridge binds that port, learns the game's own address from
//! the first packet, and forwards each way as an unreliable datagram (preserving UDP
//! semantics, so rollback is not stalled by loss). The host's bridge passes GGPO between the
//! two players of the room's match only ("!pair"): its own game (player 0) and a guest, or
//! two guests, whose datagrams it relays.
//!
//! Room messages ride one reliable QUIC stream per guest. A guest's stdin lines reach the
//! host, the host's lines are printed as "PEER <line>". The host numbers its guests 1..=3
//! (the lowest free), prints "JOINED <id>" and "LEFT <id>", each guest line as
//! "PEER <id> <line>"; its stdin "@<id> <line>" goes to that guest, any other line to every
//! guest. The joiner opens the stream with an empty line. Stdin lines that start with "!"
//! are for the bridge itself: "!public <version> <name>" lists the room while it has an open
//! seat, "!private" takes it off, "!pair <a> <b>" carries GGPO between players a and b
//! ("!pair" alone: between no one). Stdin closing ends the bridge.

use std::collections::HashMap;
use std::error::Error;
use std::net::SocketAddr;
use std::sync::{Arc, Mutex, OnceLock};

use bytes::Bytes;
use iroh::endpoint::{presets, ApplicationClose, Connection, ConnectionError};
use iroh::{Endpoint, EndpointId};
use tokio::io::{AsyncBufReadExt, BufReader};
use tokio::net::UdpSocket;
use tokio::sync::{mpsc, watch};

use crate::{rooms, short};

// 1: the star room (guest ids, "!pair"); a phase 1 bridge cannot connect to it.
const ALPN: &[u8] = b"sfxt/ggpo/1";
pub const MAX_GUESTS: u8 = 3;
/// The host closes a connection with this when every seat is taken.
const CLOSE_FULL: u32 = 1;

/// One line to the sidecar, flushed at once (it reads the pipe as lines arrive).
fn emit(line: &str) {
    use std::io::Write;
    let mut out = std::io::stdout().lock();
    let _ = writeln!(out, "{line}");
    let _ = out.flush();
}

/// The host's guests: their connection and their room stream's outgoing lines.
struct Guest {
    connection: Connection,
    lines: mpsc::UnboundedSender<String>,
}

/// What the host's bridge shares between its tasks.
struct Room {
    guests: Mutex<HashMap<u8, Guest>>,
    /// The two players GGPO flows between (0 = the host's own game).
    pair: Mutex<Option<(u8, u8)>>,
    /// The host's game, learned from the first packet it sends.
    game: Mutex<Option<SocketAddr>>,
    udp: UdpSocket,
    /// Guests in the room, for the public list.
    count: watch::Sender<usize>,
}

impl Room {
    /// Where player `from`'s GGPO goes: the other player of the pair, if `from` is in it.
    fn partner(&self, from: u8) -> Option<u8> {
        match *self.pair.lock().unwrap() {
            Some((a, b)) if a == from => Some(b),
            Some((a, b)) if b == from => Some(a),
            _ => None,
        }
    }

    async fn deliver(&self, to: u8, data: Bytes) {
        if to == 0 {
            let game = *self.game.lock().unwrap();
            if let Some(game) = game {
                let _ = self.udp.send_to(&data, game).await;
            }
        } else if let Some(guest) = self.guests.lock().unwrap().get(&to) {
            let _ = guest.connection.send_datagram(data);
        }
    }
}

/// The legacy commands' usage, also what an unknown command gets.
pub const USAGE: &str = "usage: sfxt-bridge host <udp_port> | join <node-id|code> <udp_port> | list";

pub async fn main() -> Result<(), Box<dyn Error>> {
    let args: Vec<String> = std::env::args().skip(1).collect();
    if args.first().map(String::as_str) == Some("list") {
        for line in rooms::list().await.ok_or("room list unavailable")? {
            emit(&line);
        }
        emit("END");
        return Ok(());
    }
    let usage = USAGE;
    let endpoint = Endpoint::builder(presets::N0)
        .alpns(vec![ALPN.to_vec()])
        .bind()
        .await?;
    let _ = endpoint.online().await;
    match args.first().map(String::as_str) {
        Some("host") => host(endpoint, args.get(1).ok_or(usage)?.parse()?).await,
        Some("join") => {
            let target = args.get(1).ok_or(usage)?;
            join(endpoint, target, args.get(2).ok_or(usage)?.parse()?).await
        }
        _ => Err(usage.into()),
    }
}

async fn host(endpoint: Endpoint, port: u16) -> Result<(), Box<dyn Error>> {
    // The sidecar reads this line to show/share the ticket.
    emit(&format!("TICKET {}", endpoint.id()));
    let code = Arc::new(OnceLock::new());
    tokio::spawn(short_code(endpoint.id().to_string(), code.clone()));
    let room = Arc::new(Room {
        guests: Mutex::new(HashMap::new()),
        pair: Mutex::new(None),
        game: Mutex::new(None),
        udp: UdpSocket::bind(("127.0.0.1", port)).await?,
        count: watch::channel(0).0,
    });
    tokio::spawn(control(endpoint.clone(), Some(room.clone()), None, code));

    // The host's game -> the guest it plays.
    let up = room.clone();
    tokio::spawn(async move {
        let mut buf = vec![0u8; 2048];
        while let Ok((n, from)) = up.udp.recv_from(&mut buf).await {
            *up.game.lock().unwrap() = Some(from);
            if let Some(to) = up.partner(0) {
                up.deliver(to, Bytes::copy_from_slice(&buf[..n])).await;
            }
        }
    });

    while let Some(incoming) = endpoint.accept().await {
        let room = room.clone();
        tokio::spawn(async move {
            let Ok(connection) = incoming.await else { return };
            if let Err(error) = guest(room, connection).await {
                eprintln!("sfxt-bridge: guest: {error}");
            }
        });
    }
    Ok(())
}

/// One guest of the host, from its connection until it leaves.
async fn guest(room: Arc<Room>, connection: Connection) -> Result<(), Box<dyn Error>> {
    let (lines, mut outgoing) = mpsc::unbounded_channel::<String>();
    let id = {
        let mut guests = room.guests.lock().unwrap();
        let Some(id) = (1..=MAX_GUESTS).find(|id| !guests.contains_key(id)) else {
            connection.close(CLOSE_FULL.into(), b"full");
            return Ok(());
        };
        guests.insert(id, Guest { connection: connection.clone(), lines });
        room.count.send_replace(guests.len());
        id
    };
    eprintln!("sfxt-bridge: connected");
    let (mut send, recv) = match connection.accept_bi().await {
        Ok(streams) => streams,
        Err(error) => {
            leave(&room, id, &connection);
            return Err(error.into());
        }
    };
    emit(&format!("JOINED {id}"));
    tokio::spawn(async move {
        while let Some(line) = outgoing.recv().await {
            if send.write_all(format!("{line}\n").as_bytes()).await.is_err() {
                break;
            }
        }
    });
    let lines_down = tokio::spawn(async move {
        let mut peer = BufReader::new(recv).lines();
        while let Ok(Some(line)) = peer.next_line().await {
            if !line.is_empty() {
                emit(&format!("PEER {id} {line}"));
            }
        }
    });
    // This guest's GGPO -> the other player of the pair.
    while let Ok(data) = connection.read_datagram().await {
        if let Some(to) = room.partner(id) {
            room.deliver(to, data).await;
        }
    }
    lines_down.abort();
    leave(&room, id, &connection);
    Ok(())
}

fn leave(room: &Room, id: u8, connection: &Connection) {
    let mut guests = room.guests.lock().unwrap();
    if guests.get(&id).is_some_and(|guest| guest.connection.stable_id() == connection.stable_id()) {
        guests.remove(&id);
        room.count.send_replace(guests.len());
        emit(&format!("LEFT {id}"));
    }
}

async fn join(endpoint: Endpoint, target: &str, port: u16) -> Result<(), Box<dyn Error>> {
    let (to_host, room_rx) = mpsc::unbounded_channel();
    tokio::spawn(control(endpoint.clone(), None, Some(to_host), Arc::new(OnceLock::new())));
    let connection = endpoint.connect(resolve(target).await?, ALPN).await?;
    eprintln!("sfxt-bridge: connected");
    let full = |error: &ConnectionError| {
        matches!(error, ConnectionError::ApplicationClosed(ApplicationClose { error_code, .. }) if *error_code == CLOSE_FULL.into())
    };
    let streams = match connection.open_bi().await {
        Ok(streams) => streams,
        Err(error) if full(&error) => {
            emit("FULL");
            return Ok(());
        }
        Err(error) => return Err(error.into()),
    };
    let (mut send, recv) = streams;
    // A full host's close may beat this write: the close below says FULL then.
    let _ = send.write_all(b"\n").await;
    let mut room_rx = room_rx;
    // stdin -> host
    let lines_up = tokio::spawn(async move {
        while let Some(line) = room_rx.recv().await {
            if send.write_all(format!("{line}\n").as_bytes()).await.is_err() {
                break;
            }
        }
    });
    // host -> stdout
    let lines_down = tokio::spawn(async move {
        let mut host = BufReader::new(recv).lines();
        while let Ok(Some(line)) = host.next_line().await {
            if !line.is_empty() {
                emit(&format!("PEER {line}"));
            }
        }
    });

    let udp = Arc::new(UdpSocket::bind(("127.0.0.1", port)).await?);
    let game_addr: Arc<Mutex<Option<SocketAddr>>> = Arc::new(Mutex::new(None));
    // UDP (GGPO) -> QUIC
    let up = {
        let (udp, connection, game_addr) = (udp.clone(), connection.clone(), game_addr.clone());
        tokio::spawn(async move {
            let mut buf = vec![0u8; 2048];
            while let Ok((n, from)) = udp.recv_from(&mut buf).await {
                *game_addr.lock().unwrap() = Some(from);
                if connection.send_datagram(Bytes::copy_from_slice(&buf[..n])).is_err() {
                    break;
                }
            }
        })
    };
    // QUIC -> UDP (GGPO)
    let down = {
        let connection = connection.clone();
        tokio::spawn(async move {
            while let Ok(data) = connection.read_datagram().await {
                let game = *game_addr.lock().unwrap();
                if let Some(addr) = game {
                    let _ = udp.send_to(&data, addr).await;
                }
            }
        })
    };
    if full(&connection.closed().await) {
        emit("FULL");
    }
    for task in [up, down, lines_up, lines_down] {
        task.abort();
    }
    // The host is gone. Not a return: the runtime would wait for the stdin reader's blocking read.
    std::process::exit(0);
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
        emit(&format!("CODE-ERROR {}", error.reason()));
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
        Err(error) => return emit(&format!("CODE-ERROR {}", error.reason())),
    };
    loop {
        match short::publish(&keys, &ticket).await {
            Ok(()) if slot.set(code.clone()).is_ok() => emit(&format!("CODE {}", short::display_code(&code))),
            Err(error) if slot.get().is_none() => return emit(&format!("CODE-ERROR {}", error.reason())),
            _ => {}
        }
        tokio::time::sleep(short::RENEW).await;
    }
}

/// Reads stdin from the start. A guest's lines wait in `to_host` until it is connected. The
/// host's go to its guests, and its "!" lines list the room (rooms.rs) while it has an open
/// seat and pair its players. Stdin closing (the sidecar left) takes the room off the list
/// and ends the bridge.
async fn control(endpoint: Endpoint, room: Option<Arc<Room>>, to_host: Option<mpsc::UnboundedSender<String>>, code: Arc<OnceLock<String>>) {
    let mut stdin = BufReader::new(tokio::io::stdin()).lines();
    let token = format!("{:032x}", rand::random::<u128>());
    let mut guests = room.as_ref().map(|room| room.count.subscribe());
    // Each second: list the room as soon as its code is there, then refresh it every REFRESH
    // and whenever its player count changes.
    let mut tick = tokio::time::interval(std::time::Duration::from_secs(1));
    let mut posted = tokio::time::Instant::now();
    let (mut public, mut listed) = (None::<String>, None::<usize>);
    loop {
        tokio::select! {
            line = stdin.next_line() => match line {
                Ok(Some(line)) => match (&room, line.strip_prefix('!')) {
                    (Some(room), Some(command)) => {
                        let mut words = command.split(' ');
                        match words.next() {
                            Some("public") => public = command.strip_prefix("public ").map(str::to_owned),
                            Some("private") => public = None,
                            Some("pair") => {
                                let mut ids = words.filter_map(|w| w.parse::<u8>().ok());
                                *room.pair.lock().unwrap() = ids.next().zip(ids.next());
                            }
                            _ => {}
                        }
                    }
                    (Some(room), None) => {
                        let members = room.guests.lock().unwrap();
                        let to = line.strip_prefix('@').and_then(|rest| rest.split_once(' '));
                        match to.and_then(|(id, text)| Some((id.parse::<u8>().ok()?, text))) {
                            Some((id, text)) => {
                                if let Some(guest) = members.get(&id) {
                                    let _ = guest.lines.send(text.to_owned());
                                }
                            }
                            None => members.values().for_each(|guest| { let _ = guest.lines.send(line.clone()); }),
                        }
                        continue;
                    }
                    (None, Some(_)) => continue,
                    (None, None) => {
                        if let Some(to_host) = &to_host {
                            let _ = to_host.send(line);
                        }
                        continue;
                    }
                },
                _ => break,
            },
            _ = tick.tick() => {}
        }
        let Some(guests) = guests.as_mut() else { continue };
        let players = 1 + *guests.borrow_and_update();
        let open = public.as_deref().filter(|_| players <= MAX_GUESTS as usize);
        match (code.get(), open) {
            (Some(code), Some(about)) if listed != Some(players) || posted.elapsed() >= rooms::REFRESH => {
                listed = rooms::post(code, &token, about, players).await.then_some(players);
                posted = tokio::time::Instant::now();
            }
            (Some(code), None) if listed.is_some() => {
                rooms::delete(code, &token).await;
                listed = None;
            }
            _ => {}
        }
    }
    if let (Some(code), Some(_)) = (code.get(), listed) {
        rooms::delete(code, &token).await;
    }
    // Closed, not dropped: the other side hears it now (a host its guest LEFT, a guest its host gone),
    // not at the idle timeout. Each connection first, with a moment for the close to go out.
    if let Some(room) = &room {
        for guest in room.guests.lock().unwrap().values() {
            guest.connection.close(0u32.into(), b"host left");
        }
        tokio::time::sleep(std::time::Duration::from_millis(300)).await;
    }
    let _ = tokio::time::timeout(std::time::Duration::from_secs(1), endpoint.close()).await;
    std::process::exit(0);
}
