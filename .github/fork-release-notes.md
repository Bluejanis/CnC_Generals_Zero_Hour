Unofficial GeneralsX Zero Hour build based on the November 30 upstream snapshot, after GeneralsX 1.0.9.

## Upstream changes

- Native 64-bit Windows build with SDL3, MiniAudio, FFmpeg and Direct3D 9.
- Ultrawide camera and centered UI, startup splash, and macOS Command-drag map panning.
- Savegame loading, uninterrupted music streaming, multiplayer pacing and mod archive precedence fixes.

[GeneralsX 1.0.9 release](https://github.com/fbraz3/GeneralsX/releases/tag/1.0.9) · [Upstream source snapshot](https://github.com/fbraz3/GeneralsX/commit/cdcbf61817aa3696801c617d2d4966121358b50c)

## Fork features

- Grid hotkeys and keyboard-layout-aware labels are enabled by default. Set `GridHotkeys = No` and `KeyboardOverlay = No` in `Options.ini` to turn them off.
- Customizable default keys include Select Same Type, Select All, Stop, Return to Base, Idle Worker, Beacon, and Generals Promotions. Use `KeyBindings = Retail` for the original bindings.
- Retains the saved online login on exit, supports punctuation and numpad keys, and logs map transfers to `MapTransfer.log` in the options directory.
- For multiplayer, use the same release and mod versions across players.

## Downloads

- Windows x64 — extract `windows-x64-GeneralsXZH.zip` into an existing licensed Zero Hour installation. Keep the executable and bundled DLLs together.
- macOS Apple Silicon — extract `macos-arm64-GeneralsXZH.zip` and move `GeneralsXZH.app` to Applications.

Both builds require original Zero Hour game data. Follow the [GeneralsX installation guide](https://github.com/fbraz3/GeneralsX/wiki/How-to-Install-GeneralsX).
