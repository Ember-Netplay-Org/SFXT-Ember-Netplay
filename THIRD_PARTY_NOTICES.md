# Third-party notices

SFxT Ember Netplay includes or links the following. Each keeps its own license.

| Component | Use | License |
|---|---|---|
| SF4 Ember Netplay (UI library, build, GGPO patches) | `ember/` submodule | MIT |
| GGPO (with SF4 Ember's patches) | rollback sessions (`GGPO.dll`) | MIT |
| Microsoft Detours | function hooks, the launcher's injection | MIT |
| Dear ImGui | in-game overlay and room screen | MIT |
| Sentry Native SDK, Crashpad | crash reports (`sentry.dll`, `crashpad_handler.exe`) | MIT, Apache-2.0 |
| nlohmann/json | our server's compatibility file | MIT |
| spdlog, {fmt}, zlib | logging, formatting, compression (`spdlog.dll`, `fmt.dll`, `zlib1.dll`) | MIT, MIT, zlib |
| Iroh, tokio, rustls and the Rust crates of the bridge (`sfxt-bridge.exe`) | network bridge | MIT / Apache-2.0 (per crate, see `rust/sfxt-bridge/Cargo.lock`) |
| Inter | overlay font (from SF4 Ember's UI library) | SIL Open Font License 1.1 |

Street Fighter X Tekken is © CAPCOM. TEKKEN is © Bandai Namco Entertainment. This project is not affiliated with or
endorsed by either.
