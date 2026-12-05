# Third-party notices

SFxT Ember Netplay includes or links the following. Each keeps its own license.

| Component | Use | License |
|---|---|---|
| SF4 Ember Netplay (UI library, build, GGPO patches) | the Ember library (submodule `ember/`) | MIT |
| sf4e by Anthony Danducci and contributors (codeberg.org/adanducci/sf4e) | the origin of SF4 Ember's netcode, which this project builds on through the Ember library | MIT |
| GGPO (with SF4 Ember's patches) | rollback sessions (`GGPO.dll`) | MIT |
| Microsoft Detours | function hooks, the launcher's injection | MIT |
| Dear ImGui | in-game overlay and room screen | MIT |
| nlohmann/json | settings and data files | MIT |
| spdlog, {fmt}, zlib | logging, formatting, compression (`spdlog.dll`, `fmt.dll`, `zlib1.dll`) | MIT, MIT, zlib |
| Inter | overlay font (from SF4 Ember's UI library) | SIL Open Font License 1.1 |

## Acknowledgements

- **sf4e** (Anthony Danducci and contributors, MIT, Copyright (c) 2021-2024 sf4e Contributors): SF4 Ember's rollback netcode
  is based on it, and this project reaches it through the Ember library. sf4e is not affiliated with or endorsed by this
  project, and does not maintain it.
- **XLiveLessNess** (Glitchy Scripts, LGPL-2.1, gitlab.com/GlitchyScripts/xlivelessness): the community's replacement for
  Games for Windows - LIVE, which this project's own `xlive.dll` replaces. We ship none of its code; its behaviour was
  studied from outside, and the DLC folder layout it uses is read for compatibility.

Street Fighter X Tekken is © CAPCOM. TEKKEN is © Bandai Namco Entertainment. This project is not affiliated with or
endorsed by either.
