# The Ember port: status

1. Direction: a match is an offline Versus battle the sidecar starts from the room's match data (forced picks, stage, every player human) with GGPO on the pads; the game's native online mode, its lobby and its battle object are not used.
2. Removed from the sidecar for that: the room and its screens, the native online flow (lobby walk, direct lobby calls, 2v2 pairing, the online battle's director override, plan, start gate and teardown), the EmberNet client, the bridge process and its direct room link, and the online-only address columns.
3. Removed by policy: the crash report upload (local crash and hang lines in `sfxt.log` stay) and the nightly build expiry.
4. Kept as the base of the next steps: the battle's save, load, advance, pacing and checksums, the forced Versus path, fast boot, the notices log, the F9 developer pair over direct UDP, the lab and the sync test, all on the Ember library's headers and plain Dear ImGui.
5. Next: Ember's shell in the game, then a `RollbackSession` and the room's match in place of the developer pair and the sidecar's globals; the native online design (`SFXT_ONLINE.md`, `online/`) stays as the reverse-engineering record.
