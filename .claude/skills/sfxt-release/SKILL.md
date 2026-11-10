---
name: sfxt-release
description: Build, package and publish an SFxT Ember nightly (or release) the way this repo does it: PR to main, merge, merge main into the nightly branch, push it, and watch CI publish to FRaccie/SFXT-Ember. Use when asked to ship a build.
---
# Shipping a nightly

1. Gate: `scripts/build.ps1` green, `scripts/test.ps1 -Label unit` green (once it exists), the katie-reviewer + katie-adversary pass on the branch with no CONFIRMED P1 left, and the e2e verdicts the milestone requires.
2. Version: `SFXT_VERSION` in `CMakeLists.txt` (e.g. `1.0.0`) and `SFXT_PRERELEASE` (owner, 2026-11-10: the 1.0 line ships as betas, `beta.1` = "Beta 1", one up for each quick bugfix release, Beta 2, Beta 3 ... until stable, then empty). Nightlies get `-nightly.<date>.<commit>` from CI.
   A beta or stable release: branch `release/<version>` (e.g. `release/1.0.0-beta.2`), notes in `docs/release/<version>.md` (they become the release's notes), PR to main, merge, then tag `v<version>` on main's merge commit and push the tag: `release.yml` builds, uploads the symbols and drafts "SFxT Ember Beta <n> (<version>)" in FRaccie/SFXT-Ember; check it and publish it (`gh release edit v<version> --repo FRaccie/SFXT-Ember --draft=false`).
3. `git push -u origin <branch>`; `gh pr create --base main` (body ends with the Claude Code attribution line); `gh pr merge <n> --merge`.
4. Nightly: `git fetch origin`; `git switch nightly` (create it with `git switch -c nightly --track origin/nightly` if missing); `git merge --ff-only origin/nightly`; `git merge --no-edit origin/main`; push with the full ref, because a tag is also named `nightly`: `git push origin refs/heads/nightly:refs/heads/nightly`.
5. Watch: `gh run list --branch nightly --workflow nightly.yml --limit 1`, then `gh run watch <id> --exit-status`. Check `gh release view nightly --repo FRaccie/SFXT-Ember`.
6. Pushing and merging are outward-facing: do them only when the user asked for this release.
Packages contain Ember's files only, never game files (no SFTK.exe, no game data).
