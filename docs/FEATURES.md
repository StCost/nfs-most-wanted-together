# MW Together: full feature list

Every feature of the mod, with the `scripts\MWTogether.ini` setting that controls it. The short version is in the [README](../README.md).

## Connecting

- [x] Direct connection between up to 8 PCs (one hosts, the others join), ping in the overlay
- [x] Quitting (Alt+F4 too) tells the other side right away; a game that just disappears times out
- [x] Stays connected while paused, minimized or alt-tabbed, and the game keeps running in the background
- [x] Status overlay on F8 (remembers if you hid it)
- [x] **Together** in the game's own menus: one screen from Main menu > Together, the pause menu, and Options > Together (Connection, Connect to IP when joining, Reconnect on launch, Start Host / Connect); the main menu's profile box shows your profile name and, stacked above it, the name of every other connected player. If this `speed.exe` differs, the menus stay as they are and the page below is used
- [x] Main menu logo from `scripts\MWTogether-logo.dds` if it is there (no game files changed); the logo object is made taller so the original lettering stays the same size
- [x] In-game **Together** overlay page (hold BACK on a pad in the menus): host or join, host IP, remaining menu options, your IP address and the connection state. Saving reconnects right away when needed
- [x] Join / leave notices, even with the overlay hidden
- [x] Notices use the game's own message line in the middle of the screen: joins and leaves in green, problems (connection, firewall, prologue) in orange. Long ones come in parts. In cutscenes and menus the EA Trax song banner shows them
- [x] Notices stay up for 10 seconds (`[UI] NoticeSeconds`)
- [x] Joining while the other player is in a race: you drive around freely and join the next event together
- [x] Only the player you connected to can talk to your game; packets from anyone else are ignored
- [x] Event starts and restarts are sent several times, so one lost packet can't split you into different races

## Your cars

- [x] Your own car with your full tuning, in free roam and in races
- [x] The other player's car moves smoothly (1-10 mm of jitter)
- [x] Spawn protection: two cars appearing on the same spot don't launch each other
- [x] The other player on the minimap and on the world map (blips use each car's paint colour)
- [x] A chevron in your partner's car colour over their car, or at the screen edge pointing at them (`[UI] FriendMarker`)
- [x] Each other player's 3-letter name tag (e.g. `STC`) on their chevron, minimap blip and pursuit bar (`[UI] NameTags`)
- [x] Car-to-car collisions with real impact: ram your partner and their car gets thrown on their screen too
- [x] Your own names in the race standings
- [x] Your partner's car shows brake lights, damage (dents, broken parts), steering and nitrous

## The world

- [x] Shared traffic when you're near each other
- [x] You see the other player's cops (light bars too) and the cops chasing them
- [x] When you're both chased, cops can switch to the other player
- [x] Traffic near the other player keeps full physics
- [x] The other player's traffic, cops and opponents stay on the road on your screen, even where their game has no road loaded under them
- [x] Semi trucks keep their trailers
- [x] Hitting the other player's traffic, cops or opponents pushes the real car on their PC
- [x] The pause menu and world map don't stop time while you're connected
- [x] No speedbreaker in co-op (slow motion can't work for two). The short slow-motion shots (speed traps, finish line, crash cams) play like in the normal game (`[Coop] NoSlowMotion=1` turns them off)
- [x] Smooth traffic handover: drive away from the other player and their traffic around you keeps going as your own. Come back, and their cars only show up where you can't see them appear, or quietly replace one of yours (`[Traffic] SmoothHandover`)
- [x] Shared traffic in races: the client shows the host's traffic with its own cars, so the race scripts keep working. Same positions on both screens, though the model can differ (`[Traffic] SharedInRaces`)
- [x] No cars popping up in front of you: new traffic and cops never appear within ~60 m in front of either player (`[Traffic] NoSpawnNearPlayers`)
- [x] Room for 64 cars instead of the game's 20 (`[Traffic] MaxCars`, 20..64, 64 by default). The game keeps its own 20 traffic cars and cops, and the extra room holds the copies of the other player's cars, so neither game has to delete its own cars to show yours. This works in free roam, races and pursuits. To make it possible, the mod enlarges the game's car tables to MaxCars and lets every one of the game's fixed-size lists (120 kinds) and its pool of 40 car slots grow past their built-in size instead of overrunning them
- [x] The host's traffic goes to the other player 20 cars per packet, 20 times a second. With more cars than that, racers, cops and the nearest 12 go in every packet and the others take turns, so every car is refreshed at least every few packets
- [x] Same weather on both PCs: the client gets the host's rain and wet roads (`[Coop] SyncWeather`)

## Events and races

- [x] Starting an event takes the other player along, even from the results screen of the last race
- [x] Same AI opponents on both PCs (cars, tuning, names), and on the client they follow the host's, so the race looks the same on both screens
- [x] Race positions use each player's real progress and update the moment one passes the other
- [x] Joining from far away still gives the other player a spot in the standings (in an AI car's body if their car isn't loaded on your PC yet)
- [x] Separate grid slots, and you see each other from the countdown on (`SeparateGridSlots`)
- [x] Whoever loads first keeps the loading screen up until the other has loaded too, so both intro cutscenes start together; any difference left is evened out on the grid, without a message (`StartTogether`)
- [x] At a start with no grid slot of its own for your partner, their car is shown on a free slot of the grid around you (behind you, or beside that, or beside you), never on top of a rival
- [x] Restart restarts the race for both of you, from the results screen too
- [x] AI catch-up (rubber banding) follows whoever of you is ahead, Blacklist rivals included (`CatchUpLeader`)
- [x] Race intro cutscenes play for both
- [x] A win by either of you counts for both: cash, unlocks and progress in each own career. The one still driving is finished as the winner on the spot, with the payout and the rival's progress; the winner's photo is for whoever crossed the line first, the partner gets the results list. A loss is only the loser's: the others race on (see Own pursuits / busted below) (`SharedWins`)
- [x] You see the other player's finish in your standings
- [x] Blacklist rival races: you both race the rival, the client's rival follows the host's (second race of the series too), and you each get the normal rival flow after winning
- [x] In rival races your partner has their own racer slot: a grid slot and a row in the standings (`[Coop] PartnerInRivalRaces`)
- [x] Up to 16 racers: with 8 players a race gets as many AI racers as players (at least the event's own AI), 16 car skins and rims (slots 13-16 are made at run time). The extra AI drive models of the event's AI. The event's starter works out how many racer cars the car model pool of every game holds (the smallest) and sends it with the event, so all games build the same racers; an AI racer a game has no car for is knocked out at the start on every game. The car model pool is 64 MB bigger (115536 KB), also with `MaxCars` at 20
- [x] The game's own limit of 20 cars in the world stays for traffic and cops (only copies of the other player's cars use `MaxCars`). With 16 racers in a race, a cop or traffic car that would make 21 is refused (`Budget: a new car was REFUSED - 21 car(s) in the world + 2 new`): the race keeps its 16 racers, the pursuit starts with fewer cops
- [x] Rival races also get one extra AI racer on the rival's side, with normal AI and catch-up. It drives the car the race intro shows (Ming, #10, Big Lou) when there is one (`[Coop] BossHelper`)
- [x] Rival races and story events (Razor's races, the final pursuit) only take along a partner who's at the same Blacklist rival, so nobody skips ahead. Continue on "race the rival" takes your partner to the next race too
- [x] The final pursuit loads in about a second
- [x] The prologue together: start a new career on both PCs. Each game plays its own prologue, and whoever is ahead waits on the next grid. Your partner races next to you, and the Razor race is still lost for both (`[Coop] Prologue`)
- [x] After beating a rival, each of you picks your own markers and gets your own rewards (pink slip, cash, parts)
- [x] Bounty goes to each player's own career
- [x] Quick races: the player who starts one sends its settings (laps, direction, opponents, difficulty, traffic, catch-up, cops), and every other PC starts it with the same settings
- [x] Free steering in drag races: no lanes, you steer like in any race (`[Race] FreeDragSteering`, on by default)
- [x] A restart from the other player after you left the race (results closed) takes you back into it, within 60 s
- [x] Starting an event together: when either of you starts a career race, a Blacklist race, a milestone or pursuit event, a quick race or a Challenge Series event, the other player is pulled into the same one, from free roam, the world map, any menu, the results screens or the main menu. Open menus are closed first. For a Challenge Series event or a quick race, a partner who's roaming quits to the main menu first and then loads the same event (Challenge Series: with its car). A partner who's driving another event isn't pulled out. You both get a notice and they finish their own event

## Career

- [x] Each of you keeps your own career; wins are shared, so both move forward together. Milestones, speed traps and bounty are each player's own
- [x] The safe house shows everyone's career: each other player gets a panel like yours above it, with their name, career completion, bounty and cash
- [x] Auto save (`[Career] AutoSave`, on by default): with the game's own autosave option off, your career saves in free roam a few seconds after a race, challenge or pursuit ends. With the game's option on, the game saves and the mod doesn't. Blacklist rival races are left to the game's own save after the marker picks
- [x] A cutscene you both watch is skipped only when both of you press skip
- [x] Story movies and cutscenes outside events: the other player gets a notice and waits in free roam until it's done (`SyncStoryScenes`). The next Blacklist rival's intro and the marker picks after beating a rival are each player's own: nobody waits for them. With `SyncStoryScenes=2` the movie plays on their PC too if their career is that far
- [x] Own pursuits: each of you has your own pursuit - only cops that see you chase you, and heat, cooldown, escape, busted, bounty, Cost to State and milestones are your own. The cops are one world: your partner's cops spot you when you drive past them (their chasing cops notice you at speed or at heat 2+; parked at heat 1 they leave you alone), ram and bust you, and ramming one starts your pursuit. While you're free you get the "spotted by the police" notice and see their chase on your minimap. The other players also get a notice when you hit spikes or get busted ("<name> hit spikes", "<name> got busted", a green "<name> escaped the cops"); you never get the notice about yourself
- [x] The other player's cops show on your minimap and trigger your radar
- [x] Ramming their cop starts a pursuit on you
- [x] A Blacklist pursuit (milestone, bounty) started from the Blacklist screen takes only the player who starts it; the others get a notice. With `[Coop] JoinBlacklistPursuits=1` the others are taken along to the start and the pursuit starts for them too
- [x] While another player is in cooldown, their pursuit bar stays on screen and fills up in blue
- [x] The horn fades in and out (`[Coop] HornAttackMs`, `HornReleaseMs`); the other players' horns come from where their car is (`[Coop] HornPositional`)
- [x] Busted, knocked out, totaled or out of time in an event you're both in: only you are out. The others race on; you see "You're out - your partner races on", they see "Your partner is out - you race on" (with names with 3+ players). Your Restart restarts the race for everyone, also for the ones still racing. If a partner then wins, the win counts for you too (the winner's photo replaces your losing screen)
- [x] Your partner's cops chase you in events too (Challenge Series tollbooth, races with cops): their cop seeing or ramming you starts your own pursuit
- [x] Your partner's pursuit strip shows right under yours (above your COOLDOWN bar), in the game's own meter, while you're chased too
- [x] Police roadblocks are the same for both of you, in free roam and in Challenge Series / career pursuits: the same cars, sawhorses and spike strips in the same spots, so the gap you aim for is there on both screens. Spike strips work on both sides, and a roadblock removed in one game goes in the other too. While your partner's roadblock stands near you, your game doesn't build a second one
- [x] Challenge Series pursuits: the client sees the host's traffic as in free roam, each of you has your own chase and goal, the other player's cops can spot you and start your pursuit, and a win by either of you counts for both
- [x] On the results / win / Continue screens the pursuit is frozen for you: no bust meter, no new chase
- [x] The pursuit-start camera follows the game's own cinematic camera option in Settings

## Quality of life (`[Start]`, `[UI]`, `[Input]`)

- [x] Several profiles: the quick start loads the one you used last (`[Start] LastProfile`); the first time you pick it yourself
- [x] **F1** hides the minimap, heat meter and speedometer, keeping the rear-view mirror. F1 again brings them back (`[UI] HideHudKey`)

- [x] Pads and wheels plugged in mid-game (USB or Bluetooth) work right away, d-pad included, reconnects too, and keep your bindings (`[Input] GamepadHotplug`)
- [x] Your pad keeps its bindings even when the game starts without it (`[Input] KeepPadBindings`)

## Test tools (`[Debug] TestKeys=1`)

- [x] **F5** autopilot (dev builds only): the game's AI drives your car around free roam or along the race route, using nitrous on straights (`AutoPilot`, `AutoPilotNos`). A release ASI ignores `AutoPilot=1`.
- [x] `[Window] StartInBackground=1` (dev builds only): the game starts without stealing focus, can boot in the background and stays muted until you click it. A release ASI ignores this key.
- [x] Car budget log: cars the game removed or refused to make room, a copy of the other player's car that waits because the world is full, every game list that grew past its built-in size, plus a summary every 30 s with the cars in the world and the memory in use (the game is 32-bit: 2 GB. Above 1600 MB the room above 20 cars isn't used)
- [x] `[Debug] Perf=1` logs fps, 1% lows, the worst frame and the mod's own cost every 5 seconds (also in the F8 overlay)
- [x] **F7** starts the test event (`TestEvent`) for both players
- [x] **F10 / F11** spawn or remove a copy of the other player's car, **F12** spawns a cop
- [x] Test commands in `scripts\MWTogether.cmd`, like `pursuit`, `uncop`, `ram cop` and `tp x y z`. Full list in [TESTING.md](TESTING.md)

