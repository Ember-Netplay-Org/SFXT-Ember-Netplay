//! sfxt-bridge: the one-PC hub (`hub --link <L>`), the native room (`host --base <B>`,
//! `join <ticket|code> --base <B>`; see `net.rs`), or the legacy forced-room bridge
//! (`host <udp_port>`, `join <node-id|code> <udp_port>`, `list`; see `legacy.rs`).
use std::error::Error;

use sfxt_bridge::{hub, legacy, local, net, panic};

#[tokio::main]
async fn main() -> Result<(), Box<dyn Error>> {
    // CR: a panic's dump and its PANIC line for the sidecar (panic.rs); SFXT_CRASH_TEST's bridge kinds.
    panic::install();
    // Install ring as rustls' process-wide default crypto provider (as SF4 Ember's sf4-net does,
    // tournament/client.rs). The room-list/short-code HTTP client passes it explicitly, but reqwest/rustls
    // also reach for the process default on some paths; without it those fail under Proton/Wine (the room
    // list came back "unavailable" and a public room never registered), while native Windows had a fallback.
    let _ = rustls::crypto::ring::default_provider().install_default();
    local::accept_ctrl_c();
    panic::self_test(std::env::var("SFXT_CRASH_TEST").ok());
    let args: Vec<String> = std::env::args().skip(1).collect();
    match args.first().map(String::as_str) {
        Some("hub") => hub::main(&args[1..]).await,
        Some("host" | "join") if net::is_net(&args) => net::main(&args).await,
        Some("host" | "join" | "list") => legacy::main().await,
        // The legacy answer, without binding an endpoint first.
        _ => Err(legacy::USAGE.into()),
    }
}
