# MW Together: development

## Build from source
- Visual Studio 2022 with the C++ workload (MSVC x86).
- Run `build.bat`. It produces `build\MWTogether.asi`. When this folder sits inside the game folder
  (`<game>\MWTogether-src\`), the script also installs the plugin into `<game>\scripts\`.
  That is a dev build with the test keys and commands ([TESTING.md](TESTING.md)); `set MWT_RELEASE=1` first for a
  release build without them (`tools\release.ps1` and the workflow do this).
- Nothing builds automatically on GitHub. The **Build** workflow under **Actions** runs only when you start it
  by hand: it builds the plugin, runs the tests and packages the zip (the ASI loader is a separate
  required download; see Install). Give it a version number and it also creates the GitHub release.
- Local release, without Actions: `tools\release.ps1 -Version 1.7.16` publishes the release (always a normal
  release marked latest; there are no pre-releases). `-DryRun` only builds the zip in `dist\`.
- After every release, update the mod pages so only the newest version is listed:
  - Nexus Mods: upload the zip as an **Update** of the current main file, with "Archive existing file" ticked, "Update mod
    version" ticked and the changelog filled in; archive any other older file still under Main / Optional / Update.
    Archive, never delete.
  - NFSMods: Edit the mod, set the version, upload the zip (it becomes "Latest Version"). The site has no way to hide or
    archive old files per file, so the older ones stay listed as "Old Version".
- GitHub shows the SHA256 of every release asset, and files built by the workflow carry a build provenance
  attestation: `gh attestation verify MWTogether.zip --repo StCost/nfs-most-wanted-together`.

## Testing
The network code, the config reader and the remote-car maths have tests that run without the game:

```
tests\build_tests.bat
```

It builds `build\tests.exe` and runs it, then runs the same tests again under AddressSanitizer when your
MSVC supports it. Tests include: packet layouts and protocol version, connecting / leaving / timeouts,
snapshot interpolation and extrapolation, clock sync, traffic / event / roster / restart packets, `MWTogether.ini`
parsing, and fuzz tests that throw several hundred thousand random and damaged datagrams at the packet
handler to make sure nothing a network can deliver crashes the game. Exit code 0 means everything passed.

Everything that needs the game - the test commands, the two-PC scenarios (`tools\coop-test.ps1`) and what a pass looks like - is in [TESTING.md](TESTING.md).

What the tests can't cover is everything inside the game itself (spawning cars, races, cops): that still needs
two PCs. See [CONTRIBUTING.md](../CONTRIBUTING.md) for the details and for adding tests.

## How it works
`MWTogether.asi` is loaded by the ASI loader inside `speed.exe`. It hooks Direct3D 9 `Present` to run once per
frame on the game thread, and it patches game code and vtables at known v1.3 addresses, found by reverse
engineering. Remote cars are real game vehicles (`PVehicle`) whose rigid bodies are set every frame from
interpolated network snapshots. Race opponents and traffic of the other PC are "mirrors" driven the same way.
The code is in `src/`:

| File | What |
|---|---|
| `main.cpp` | frame loop, hotkeys, overlay text, start-up patches |
| `net.*` | UDP protocol (hello, state, car info, traffic, truck trailers, events, roster, restart, keep-alive) |
| `netutil.h` | pure helpers: interpolation maths, traffic ids, race traffic binding, traffic handover rules (camera view, when a car may appear or go), name limits, validation of received numbers |
| `game.cpp` | vehicles, spawning, the other player's car (ghost), race integration, autopilot |
| `traffic.inl` | traffic, cop and race-opponent mirroring |
| `budget.inl` | the game's 20-car budget, logged |
| `event.inl` | shared event start, roster, co-op rules (speedbreaker, no pause, restart sync) |
| `coopwin.inl` | shared wins |
| `bosshelper.inl` | rival races together: the partner's racer slot and the extra AI racer |
| `pursuit.inl` | each player's own pursuit in one world of cops: their cops spot, ram and bust us, show on the minimap and radar; their bar under ours (above our COOLDOWN bar) |
| `follow.inl` | going along to a Blacklist pursuit |
| `nis.inl`, `story.inl` | cutscene skip voting, story movies and scenes |
| `profile.inl` | the name you go by: your career profile's alias |
| `weather.inl` | the same rain on both PCs |
| `stream.inl` | world streaming around the other player |
| `minimap.inl`, `worldmap.inl` | player blips |
| `peerbar.inl` | the partner's pursuit strip: a copy of the game's own, under yours (above your COOLDOWN bar) |
| `marker.inl` | the partner's chevron over their car / at the screen edge |
| `hud.inl` | F1: hide the minimap and the gauges |
| `nativeui.cpp` | Together in the game's menus (Options and Main menu entries, the settings list, text entry, the profile box) |
| `logo.cpp` | the main menu logo from `scripts\MWTogether-logo.dds` (taller Together variant, original lettering size kept) |
| `boot.inl` | skip the load-complete screen, last profile, final pursuit load fix |
| `input.*`, `pad.cpp` | DirectInput, gamepad hot-plug and bindings; AutoStart menu automation in dev builds only |
| `overlay.*` | D3D9 hooks and the status overlay |
| `*util.h` | the rules that don't need the game (pursuit, race, ground, prologue, profiles, notices), covered by `tests\` |

