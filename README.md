# SFXT Ember Netplay

Rollback netplay for Street Fighter X Tekken (PC): an injected sidecar (GGPO rollback,
in-game room screen), its launcher, and `sfxt-bridge`, which carries the match over
Iroh (no port forwarding) or direct IP.

## Layout

- `src/sfxt/`: launcher, sidecar, room protocol and room screen
- `rust/sfxt-bridge/`: the Iroh bridge (`cargo build --release`)
- `docs/design/SFXT_ROOM.md`: the room design
- `ember/`: [SF4 Ember Netplay](https://github.com/FRaccie/SF4-Ember-Netplay) (submodule,
  branch `sfxt-host`), whose UI library, build and dependencies this builds on

## Build (Windows, x86)

```
git submodule update --init
cmake -S ember -B build -DSFXT_SOURCE_DIR=%CD% <Ember's usual vcpkg/toolchain options>
cmake --build build --target SfxtSidecar SfxtLauncher
```

## Credits

Builds on SF4 Ember Netplay and its UI (MIT, see `ember/LICENSE`).

## License

MIT, see `LICENSE`.
