# NFS MW Together: co-op career for Need for Speed: Most Wanted (2005)

![NFS MW Together](docs/mwt-logo.png)

Play the Most Wanted career with friends. Up to 8 players, over LAN, a VPN or the internet.

A **co-op mod for Need for Speed: Most Wanted 2005** (PC, v1.3). Up to 8 players go through the
**career together**: free roam with traffic, races against the AI, the Blacklist, police chases,
each in their own car. Works over LAN, a VPN (Hamachi, Radmin VPN, ZeroTier), or directly over the internet to the host's public IP.
The mod aims for the best vanilla experience in co-op: the game's own menus, screens and career, played together.

**Get it:** [GitHub releases](https://github.com/StCost/nfs-most-wanted-together/releases/latest) · [Nexus Mods](https://www.nexusmods.com/needforspeedmostwanted2005/mods/366) · [NFSMods](https://nfsmods.xyz/mod/8207)

**Tested by the developers:** the Blacklist up to #8 and the Challenge Series up to #21, all in co-op. Playable and fun, 9/10. Minor sync issues remain on the joining player's side only: physics, traffic and police movement can be slightly off compared to the host. Playtesting and fixes continue until the whole game is completed together.

**Known issues:** the race standings show 4 rows, so with 5 or more racers some are not listed. The partner's car sometimes shows without tyres in races.

<table>
<tr><td><img src="docs/screenshots/01_race_start_side_by_side.jpg" alt="Race start together"></td><td><img src="docs/screenshots/02_start_grid_together.jpg" alt="On the grid together"></td></tr>
<tr><td><img src="docs/screenshots/04_chase_partner_and_cop.jpg" alt="Chased together"></td><td><img src="docs/screenshots/08_race_both_names.jpg" alt="Both names in the standings"></td></tr>
</table>

*A.K.A.: NFS MW co-op, NFSMW multiplayer career, Most Wanted 2005 coop campaign, NFS Most
Wanted online free roam with a friend, Need for Speed Most Wanted two player mod.*

<details open><summary><h2>Install</h2></summary>


1. Download [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases), the x86/Win32 `dinput8.dll` build ([v10.0.4](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases/tag/v10.0.4) is the one we tested), and put `dinput8.dll` next to `speed.exe`.
2. Download **[MWTogether.zip](https://github.com/StCost/nfs-most-wanted-together/releases/latest/download/MWTogether.zip)** (the latest release) and unpack it into your game folder, next to `speed.exe`.
3. Run `speed.exe` as usual. The game stops at the main menu: pick the **Together** icon there,
   set **Connection** to **Host** or **Join**, and (if joining) enter the host's IP under
   **Connect to IP**. Press **Start Host** or **Connect**. **Stop Host** / **Disconnect** end the session.
4. Do the same on the other PC. The game loads your career into free roam and connects you on its own.
5. To update, unpack the new zip over the old one. Your settings (`scripts\MWTogether.ini`) stay. Leave the existing `dinput8.dll` as is.

You can play the prologue (the opening BMW races) together too: start a new career on both PCs.


</details>

<details open><summary><h2>You need</h2></summary>


- Need for Speed: Most Wanted (2005) for PC, patched to **v1.3**. No game files are included, bring your own copy.
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader/releases), the x86/Win32 `dinput8.dll` next to `speed.exe` (v10.0.4 is the build we tested).
- The same version of the mod on every PC.
- A LAN, a VPN (Hamachi, Radmin VPN, ZeroTier), or a direct connection over the internet.
- If you want to play over a **direct public IP, no VPN**: the host needs a public IP, **UDP port 47555** forwarded to their PC on the router, and UDP 47555 allowed for `speed.exe` in the firewall. The other player joins with the host's public IP. If the host's ISP uses CGNAT (the router's WAN address differs from the IP that sites like whatismyip show), port forwarding won't work; use a VPN instead.
- If one of you can't see the other, a firewall or another VPN (Surfshark, say) is blocking it. Allow UDP 47555 for `speed.exe` on that PC or pause the VPN. The game tells you when only one side gets through.


</details>

<details open><summary><h2>What to expect</h2></summary>


- **Your own cars.** You both drive your own car with your tuning and visuals, damage and brake lights included.
- **Events together.** Start any career event and your partner comes along: same opponents, same start, and you see each other.
- **Shared wins.** If one of you wins, you both win. Whoever is still driving gets finished as the winner right there. The winner's photo is for whoever crossed the line first; the partner gets the results list, with the win, cash and progress counted.
- **Shared losses.** If one of you loses (knocked out, totaled, out of time in a Challenge Series event), you both lose: the partner still driving gets the losing screen too.
- **Police.** In free roam you share the cops: same heat, you lose them together, and if one of you is busted while you're both chased, you both are. Your partner's cops show on your minimap and set off your radar. In an event you're both in (Challenge Series, races with cops) your partner's cops chase you too, and if one of you gets busted, you both are.
- **One world.** Shared traffic when you're close, collisions between your cars, blips on the minimap and the map.
- **Saves.** Each of you keeps your own career save on your own PC, as in the plain game.


</details>

<details><summary><h2>Compared with other multiplayer options</h2></summary>


MW Together aims for the vanilla game played together. Other projects, from their own pages (not tested by us):

| | **MW Together** | **Most Wanted Online (MWO)** | **Original online, self-hosted server** | **Vanilla LAN** |
|---|---|---|---|---|
| Career | ✅ The game's own career, together | ⚠️ Altered: own cars, races and online content | ❌ Lobby races only | ❌ Single player only |
| Menus and screens | ✅ The game's own | ⚠️ Changed | ✅ Original lobby | ✅ Original |
| Free roam together | ✅ With traffic | ✅ | ❌ | ❌ |
| Police | ✅ Shared: same heat, cops, busts and escapes | ⚠️ Players can drive as cops; AI cops are not shared | ❌ | ❌ |
| Races vs AI together | ✅ Same opponents and start; one wins, both win | ❌ Player races | ❌ | ❌ |
| Collisions between players | ✅ Synced | ⚠️ Not in sync | ? | ? |
| Your own save | ✅ Each keeps their career save | ❌ Server account | ❌ | ❌ |
| Players | Up to 8 | Races up to 16, free roam more | 4 | 4 |
| Account | ✅ None | ⚠️ Needed for the PC client | ⚠️ On your server | ✅ None |
| Server | ✅ One player hosts | ❌ Central servers | ⚠️ A Linux server you run | ✅ None |
| Connection | LAN, VPN or direct IP | Internet | Internet / your server | LAN |
| Other mods | ASI mod next to speed.exe | ❌ No client-side mods | Conflicts with plugins patching the same code | ✅ |


</details>

<details open><summary><h2>Community</h2></summary>


- **[YouTube](https://www.youtube.com/@StCost)**: gameplay videos of the mod.
- **[Discord](https://discord.com/invite/xQwWSFDC8Y)**: the Dreaming Saints server.


</details>

<details><summary><h2>Features</h2></summary>

The full list, with the setting for each feature: [docs/FEATURES.md](docs/FEATURES.md).

**Connecting**
- Up to 8 PCs: one hosts, the others join. Host or join from the game's own menus (main menu, pause menu, Options).
- Stays connected while paused, minimized or alt-tabbed.
- Join and leave notices on the game's message line. Status overlay on F8.

**Your cars**
- Your own car with your tuning, in free roam and in races.
- Your partner's car moves smoothly and shows brake lights, damage, steering and nitrous.
- Collisions between your cars.
- Your partner on the minimap and world map, with a chevron and a 3-letter name tag over their car.

**The world**
- Shared traffic near each other, also in races.
- The same weather on all PCs.
- No traffic or cops popping up right in front of you.
- No speedbreaker in co-op. The pause menu and the map don't stop time.

**Events and races**
- Starting any event takes your partner along: career races, Blacklist races, milestones, pursuit events, quick races and the Challenge Series.
- Same AI opponents, separate grid slots, and a loading screen that waits for both of you.
- Live race positions for both. Restart restarts the race for both.
- A win by either of you counts for both. A loss counts for both too.
- AI catch-up follows whoever of you is ahead.
- Blacklist rival races together, with one extra AI racer on the rival's side.
- A quick race starts with the same settings (laps, opponents, traffic, cops) on every PC.
- Free steering in drag races: no lanes (`[Race] FreeDragSteering`).
- Shared milestones and speed traps for your current rival.
- The prologue works in co-op.

**Police**
- Shared heat. You get busted or escape together, in free roam and in events.
- Your partner's cops chase you too and show on your minimap and radar.
- The same roadblocks and spike strips on both screens.
- Cost to State and bounty count for both.
- Blacklist pursuits take your partner along to the start.

**Career**
- Each of you keeps your own career and save.
- A cutscene you both watch is skipped only when both of you press skip.
- With the game's own autosave off, the mod saves your career after races, challenges and pursuits (`[Career] AutoSave`).

**Quality of life**
- The quick start loads the profile you used last.
- F1 hides the minimap, heat meter and speedometer.
- Pads and wheels plugged in mid-game work right away, d-pad included, and keep your bindings.

</details>

<details><summary><h2>Configuration</h2></summary>

All options are in `scripts\MWTogether.ini`, with a comment on each. Sections:
`[Network]`, `[Ghost]`, `[Traffic]`, `[Career]`, `[Race]`, `[Start]`, `[Coop]`, `[UI]`, `[Window]`, `[Input]`, `[Debug]`.

</details>

<details><summary><h2>Build and test</h2></summary>

- Build: Visual Studio 2022 (C++ workload, MSVC x86), then run `build.bat`. It makes `build\MWTogether.asi`.
- Tests that run without the game: `tests\build_tests.bat`.
- Release steps, the in-game test tools and how the code is laid out: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md).

</details>

<details><summary><h2>Contributing</h2></summary>

Pull requests welcome, see [CONTRIBUTING.md](CONTRIBUTING.md).


</details>

<details><summary><h2>License</h2></summary>

MIT - see [LICENSE](LICENSE). Ultimate ASI Loader is a separate required download (also MIT): [THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).


</details>

<details><summary><h2>Credits</h2></summary>

- Reverse-engineering references: NFSPluginSDK (MW05 headers), MostWantedTimeTrialGhosts and
  nya-common-nfsmw (MPL-2.0), ExOpts.
- [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader) by ThirteenAG.
- Need for Speed and Most Wanted are trademarks of Electronic Arts. This is an unofficial fan project, not affiliated with EA.


</details>
