---
name: sfxt-release
description: Build, package and publish an SFxT Ember nightly (or release) the way this repo does it: PR to main, merge, merge main into the nightly branch, push it, and watch CI publish to FRaccie/SFXT-Ember. Use when asked to ship a build.
---
# Shipping a nightly

1. Gate: `scripts/build.ps1` green, `scripts/test.ps1 -Label unit` green (once it exists), the katie-reviewer + katie-adversary pass on the branch with no CONFIRMED P1 left, and the e2e verdicts the milestone requires.
2. Version: `SFXT_VERSION` in `CMakeLists.txt` (e.g. `1.0.0`); nightlies get `-nightly.<date>.<commit>` from CI.
3. `git push -u origin <branch>`; `gh pr create --base main` (body ends with the Claude Code attribution line); `gh pr merge <n> --merge`.
4. Nightly: `git fetch origin`; `git switch nightly` (create it with `git switch -c nightly --track origin/nightly` if missing); `git merge --ff-only origin/nightly`; `git merge --no-edit origin/main`; push with the full ref, because a tag is also named `nightly`: `git push origin refs/heads/nightly:refs/heads/nightly`.
5. Watch: `gh run list --branch nightly --workflow nightly.yml --limit 1`, then `gh run watch <id> --exit-status`. Check `gh release view nightly --repo FRaccie/SFXT-Ember`.
6. Pushing and merging are outward-facing: do them only when the user asked for this release.
Packages contain Ember's files only, never game files (no SFTK.exe, no game data).
