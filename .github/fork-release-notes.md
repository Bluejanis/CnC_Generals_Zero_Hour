Unofficial GeneralsX Zero Hour build based on GeneralsX 1.5.0.

All players need this release, otherwise matches with AI players go out of sync.

## New in 1.6.5

- **The game updates itself.** At start it looks for a newer release of this fork and downloads it in the background while you are in the menus (slowly during a match), checked against GitHub's checksum. It installs when you quit; the button at the bottom right shows the download and then *Update … ready - click to restart*. Windows replaces the files in the game folder and keeps your own files there (Options.ini, hotkeys), Mac swaps GeneralsXZH.app, the Linux Flatpak reinstalls its bundle. A folder the game cannot write to (Program Files, or a Mac app started from Downloads) gets a button to the release page instead. Install this release by hand once; later ones arrive by themselves.
- Air Force AI attacks with its Raptor wing only where it has seen the whole route. Elsewhere the wing covers its allies. On Hostile Dawn the pocket now loses about half as many aircraft.
- Air Force AI takes the Spy Drone with its first promotion and the Carpet Bomb with its second, and uses both. Where the enemy starts close, as on Defcon 6, its Raptor wing stops at eight Raptors, so more money goes to the ground army. Where it starts far, as on Twilight Flame, the wing grows to twenty Raptors once the money is there, and to twenty-four when the AI is rich.
- AI units use their own abilities: Comanches fire rocket pods into groups of enemies (the AI now buys the upgrade), Jarmen Kell shoots the crews out of expensive vehicles, Missile Defenders fire their laser-guided missiles and Black Lotus shuts down enemy vehicles. Rockets are not fired where they would hit your own units.
- AI teammates join your attacks. When six or more of your units fight at an enemy base, your AI allies send their free army there, at most every 45 seconds. Allied AIs already attacked together; now they also follow a human teammate.
- AI players place a new Supply Center only where no own one already serves the pile, and also use a supply in their own base that they have not seen yet. On Tournament Desert the rush AI built 12 to 17 Supply Centers before, several of them side by side; now it builds 4 to 6.
- AI attacks go for supply buildings, then the Propaganda or Strategy Center, war factories and airfields, then power plants and barracks. The Command Center comes last. Power plants rank higher when they power base defenses.
- AI artillery that outranges a base defense shells it, while shorter-ranged units wait outside its reach. The range check reads a Patriot Battery's own range, not the longer range it borrows from a neighbouring Patriot.
- Away from Hostile Dawn the Raptor wing guards the side of the base the enemies come from, and Raptors remember where hidden anti-air shot at them.
- Stinger Site soldiers stay at their site. Before, the AI sent them on raids, where they died and the site replaced them for free.
- The AI trace (`-aiTrace`) also logs captured oil derricks, money from scripts and crates, construction sites and the AI's attack targets.
- Replays from 1.6.2 and later play back unchanged.

## New in 1.6.4

- Press **Pause/Break** or use **Pause** and **Resume** in the in-game menu. In multiplayer only the host pauses, and play resumes after two minutes. A pause no longer opens the disconnect window.
- The online host keeps Rush and Maverick army, color, start and team selections when returning to the same lobby. A lobby refresh no longer switches the host back to an older map.
- AI superweapons aim at the largest group of enemy units and buildings, across all opponents.
- GLA AI fills its tunnels with its strongest units and a worker, then launches the Sneak Attack. They come out together at the new tunnel, and the worker digs another Tunnel Network there. While that tunnel stands and the fight goes well, more units follow through it. The raiders split up and go for aircraft on the ground and working supply units first.
- GLA AI sends Rebels to the oil derricks on its side early and builds a Tunnel Network beside each derrick it holds. It starts the capture research as soon as it sees a free derrick and trains missing Rebels sooner.
- GLA AI uses its tunnels as one network: when an outlying tunnel comes under attack, idle units at home travel through the network and the healthy ones come out there. Units healing inside stay. Stealth GLA AI prefers Quad Cannons.
- Air Force AI builds ten Raptors before any Stealth Fighter, and Stealth Fighters only after seeing enemy units use tunnels. Against Stealth GLA it holds its Spy Satellite only while a Stealth Fighter with Bunker Busters is ready.
- Saved games keep the AI's plans, such as a running Sneak Attack raid or Raptor strike.
- On Hostile Dawn, King Raptors gather before strikes and fly around known anti-air. With four or more ready, pairs hit several Quad Cannons or Gattling Tanks at the same moment. Two Raptors attack an Emperor or Overlord, one an ordinary tank. The pocket skips barracks.
- On other maps with at least three players per team, the Air Force AI adds the same Raptor wing from minute 10, once its base stands: up to twelve Raptors next to its ground army, with paired strikes on anti-air. Starting it earlier left the base open on Defcon 6.
- Flanks keep mobile anti-air near the pocket entrance and spread the rest across the oil approaches. Surplus vehicles advance, and Tank Hunters can occupy nearby bunkers.
- After a desync the game writes a report of about 66 MB to the Debug folder. Only the newest five are kept now.
- Replays from 1.6.2 and later play back unchanged. Replays from 1.6.1 and older go out of sync.

## New in 1.6.3

- On Hostile Dawn, place an Air Force General in the corner between two allies on a three-player team. Maverick and Rush automatically coordinate the pocket and flanks. You can play any of the three roles yourself.
- The pocket builds King Raptors, patrols friendly airspace and attacks in pairs. Against GLA, Stealth Fighters use Bunker Busters and the Raptors target the same tunnel to catch the evacuation. Air Force reserves Spy Satellite to maintain detection on Stealth tunnel approaches.
- Flanks contest oil derricks, provide anti-air cover, intercept capture infantry near held oil and support Raptor strikes. The AI can share a flank supply once its owner has a second source and enough cash.
- Air Force prioritizes targets already engaged by allies, checks the approach before raiding exposed airfields and keeps a reserve. Raptors turn back if they spot new anti-air defenses on approach.
- GLA limits Radar Vans on every map. It counts queued ones and builds Quads instead of duplicates. Fixed defenses cover the approaches. Infantry can finish capture orders without being reassigned to scouting.
- Online AI slots keep army, color, start and team selections across refreshes and AI changes. The host checks that guests received the same settings.

## New in 1.6.2

### Team play and replays

- LAN and Generals Online check the simulation profile and tick rate, also with No Rush off.
- Random starts favor nearby teammates and keep manually selected positions.
- Maverick and Rush allies share targets, assemble for timed attacks, help threatened allies and divide supplies. They adjust production to scouted threats and send damaged units for repairs. Rush can switch to rebuilding after costly raids.
- During No Rush, AI players start mobilizing in the last 30% of the countdown, up to three minutes. Base defenses wait until the final minute.
- Keep Last Replay and save an extra copy with the date, map, version, No Rush duration and armies grouped by team. Set AutoNameReplays to no in Options.ini to disable automatic naming.
- Hold Alt during replay playback with the player list enabled to see spending, estimated army value and the latest AI decision alongside income.

### No Rush

- Hosts choose No Rush in the Skirmish and LAN lobbies, and when creating a Generals Online game. The choices are Off, 5m, 10m, 15m, and 20m.
- While the countdown runs, hostile attacks and captures against a player's units and buildings in their starting base are blocked. You can scout enemy bases and fight in neutral territory. Scouts inside an enemy base can be attacked by that base's defenders.
- AI armies prioritize supplies and renewable income, then prepare defenses in the final minute based on their scouting. They keep their Command Centers for the whole match.
- Online guests confirm the host's rule before the match can start. Use matching versions on both sides of a LAN match.

### Rush AI

- Added Rush AI as a selectable opponent. Its openings use both armies when the opponent faction is known.
- Rush AI fields Humvees with Missile Defenders, uses Chinese Helix or War Factory openings by matchup, and pressures early with GLA Technicals.
- Outside No Rush, Rush AI sells its Command Center once it has enough builders and a supply site. Loaded Humvees use passenger weapon range and a clear withdrawal path to kite.

### AI openings and economy

- AI players build defenses where the closest enemies enter their base, for example at the side ramps on Defcon 6. Before, these defenses followed path markers that many maps do not have.
- AI players keep their buildings and defenses on the level of their base, if there is space. In small bases, such as the top and bottom of Defcon 6, they built many of them down in the open.
- GLA AI starts with a Supply Stash. USA and China AI start with power, send the second dozer to build the barracks, and use the first dozer for the first Supply Center when power is ready. A safe second supply inside the base can support another early Supply Center.
- AI construction safety ignores harmless effects such as Spy Satellite markers. One of these markers prevented a China ally from building in its own base on Defcon 6.
- Maverick armies invest in renewable income as the match progresses, using hackers, Supply Drop Zones, or Black Markets according to faction.
- Starting a new skirmish or an online match with one human player refreshes the random seed.

## New in 1.6.1

- AI players share the supplies of a map better with their allies. They no longer build at supplies that an ally uses or that are in the base of an ally. Supplies outside of the bases are free for everyone. If an ally has no worker left and no building that can produce one, the AI may use the unused supplies in that base.
- AI players no longer build supply centers next to enemy bases. They only use supplies that are not much closer to an enemy than to their own team.
- A Maverick Army AI that runs out of supplies saves its money for the next supply center, instead of spending it on units and defenses first.
- AI players always find a place for the supply center in their own base. In a crowded base they could end up without one for the whole match, which also blocked all their other buildings.
- Replays of online matches contain the AI players, so they can be watched. Online replays with AI players from older versions stay unusable.
- What a Maverick Army AI knows about enemy buildings no longer depends on the settings and the frame rate of each PC. This made replays go out of sync and could do the same to online matches.

## New in 1.6.0

- "Load Game" also works in online lobbies that record statistics.
- The player list in the lobby shows all AI players, including Maverick Army, without scrolling.
- After a lost connection in an online match, all players return to the lobby list and are told that the match was saved and how to continue it.
- Linux download (Flatpak).
- Multiplayer savegames: save a match in the quit menu, then continue it with "Load Game" in a lobby. The save is copied to every player who needs it. In the online lobby this only happens in lobbies with a password.
- Custom maps are copied to the other players in the lobby, before the host starts the match. If a player has a different version of the map, that version is moved to the `MapBackups` folder in the user data of the game.
- If the connection to a player is lost, the match is saved automatically. After the score screen, the host's LAN lobby reopens with this save and the other players join it again.

Multiplayer savegames are tested on Windows, over LAN and in the online lobby, and between Windows and Linux. They are not tested on macOS yet.

## Fork features

- Grid hotkeys and keyboard-layout-aware labels are enabled by default. Set `GridHotkeys = No` and `KeyboardOverlay = No` in `Options.ini` to turn them off.
- Customizable default keys include Select Same Type, Select All, Stop, Return to Base, Idle Worker, Beacon, and Generals Promotions. Use `KeyBindings = Retail` for the original bindings.
- Logs map transfers to `MapTransfer.log` in the options directory.
- For multiplayer, use the same release and mod versions across players.

## Downloads

- Windows x64 — extract `windows-x64-GeneralsXZH.zip` into an existing licensed Zero Hour installation. Keep the executable and bundled DLLs together.
- macOS Apple Silicon — extract `macos-arm64-GeneralsXZH.zip` and move `GeneralsXZH.app` to Applications.
- Linux x64 — run `flatpak install --user linux-x86_64-GeneralsXZH.flatpak` and put the Zero Hour game data into `~/GeneralsX/GeneralsZH`. It replaces an installed Flatpak of the original GeneralsX.

All builds require original Zero Hour game data. Follow the [GeneralsX installation guide](https://github.com/fbraz3/GeneralsX/wiki/How-to-Install-GeneralsX).
