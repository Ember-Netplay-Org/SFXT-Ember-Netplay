A fake Steam tree for `tests/linux/test-install.sh`: Steam's own folder (`steam/`), a second library holding
Street Fighter X Tekken (209120) with an empty Proton prefix (`library/`), and a Community copy (`community/`).
The test copies it to a temporary folder and fills `@STEAM@`/`@LIBRARY@` in `libraryfolders.vdf.in`; the binary
`shortcuts.vdf` (one unrelated shortcut) is written by the test. The `SFTK.exe` files are text placeholders.