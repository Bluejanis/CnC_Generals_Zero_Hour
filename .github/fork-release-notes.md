Unofficial GeneralsX Zero Hour build based on GeneralsX 1.5.0. Pre-release for testing.

## Upstream changes since the last fork release

- Native graphics drivers: Direct3D 11 on Windows and Metal on macOS, with the previous drivers selectable in the GeneralsX options.
- Smarter Maverick Army AI, and a Maverick difficulty in General's Challenge.
- Fix for changing the resolution in game on Windows x64.
- Multiplayer freeze, map transfer path and pathfinding fixes, and an option to keep audio playing in the background.

[GeneralsX 1.5.0 release](https://github.com/fbraz3/GeneralsX/releases/tag/1.5.0) · [GeneralsX 1.0.10 release](https://github.com/fbraz3/GeneralsX/releases/tag/1.0.10)

## Fork features

- Grid hotkeys and keyboard-layout-aware labels are enabled by default. Set `GridHotkeys = No` and `KeyboardOverlay = No` in `Options.ini` to turn them off.
- Customizable default keys include Select Same Type, Select All, Stop, Return to Base, Idle Worker, Beacon, and Generals Promotions. Use `KeyBindings = Retail` for the original bindings.
- Logs map transfers to `MapTransfer.log` in the options directory.
- For multiplayer, use the same release and mod versions across players.

## Downloads

- Windows x64 — extract `windows-x64-GeneralsXZH.zip` into an existing licensed Zero Hour installation. Keep the executable and bundled DLLs together.
- macOS Apple Silicon — extract `macos-arm64-GeneralsXZH.zip` and move `GeneralsXZH.app` to Applications.

Both builds require original Zero Hour game data. Follow the [GeneralsX installation guide](https://github.com/fbraz3/GeneralsX/wiki/How-to-Install-GeneralsX).
