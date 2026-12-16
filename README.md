<p align="center">
  <img src="assets/generalsx-zh_icon.png" alt="GeneralsX Logo" width="128" height="128">
</p>

<h1 align="center">GeneralsX</h1>

<p align="center">
  <strong>Play Command & Conquer: Generals – Zero Hour on Windows, macOS and Linux, together in cross-platform multiplayer.</strong>
</p>

<p align="center">
  <a href="https://github.com/Bluejanis/GeneralsX/releases/latest"><img src="https://img.shields.io/github/v/release/Bluejanis/GeneralsX?display_name=tag&style=flat&label=Release" alt="GitHub Release"></a>
  <a href="https://github.com/fbraz3/GeneralsX/wiki"><img src="https://img.shields.io/badge/Wiki-Documentation-blue.svg" alt="Project Wiki"></a>
</p>

---

**GeneralsX** lets you run **Command & Conquer: Generals** and **Zero Hour** natively on **Windows, macOS and Linux**. Built on a modern open-source engine stack, it brings back smooth gameplay, seamless cross-platform online multiplayer, and full compatibility with original campaigns, mods, and replays on modern computers.

## ⭐ Added in This Version

- 💾 **Multiplayer savegames**: Save a match in the quit menu and continue it later with **Load Game** in the lobby. Players who don't have the save get a copy from the host (in online lobbies only if the lobby has a password).
- 🗺️ **Custom maps are copied in the lobby**: Players who don't have the host's map get it before the match starts.
- 🔌 **Lost connections don't end the match**: The match is saved automatically. In LAN lobbies, the host's lobby then reopens with this save and the other players join again by themselves.
- ⌨️ **Grid hotkeys and custom key bindings**: Commands follow their position on the keyboard, and the buttons show the keys of your keyboard layout.
- 🤖 **Fair AI allies**: AI players don't take the supplies of their own team.

## ✨ Highlights

- 🌐 **Cross-Play Online Multiplayer**: Native online matchmaking and lobbies powered by **GeneralsOnline (NGMP)**. Play seamlessly across **macOS, Linux, and Windows** without GameSpy, Hamachi, or VLAN tools.
- 💻 **Native Modern Performance**: Runs natively on **macOS** (Apple Silicon), **Linux** (x86_64), and **Windows**. No legacy 32-bit baggage.
- 🌋 **Modern Graphics**: Replaces the ancient DirectX 8 backend with Vulkan translation via DXVK for smooth performance on modern monitors and GPUs.
- 🔊 **Updated Audio & Video**: Crystal-clear cross-platform audio powered by **MiniAudio** and full video cinematics support via FFmpeg.
- 🎯 **100% Retail Compatibility**: Full support for original singleplayer campaigns, Skirmish vs AI, replays, and community mods.
- 📦 **Generals & Zero Hour**: Play both the base game and the expansion from a unified, modern codebase.
- 🌍 **Browser version by fbraz3**: Zero Hour single-player at **[play.generalsx.org](https://play.generalsx.org/)**, without the additions above.

---

## 🚀 Getting Started

### Download & Play
Ready-to-run Zero Hour releases of this fork are available for Windows (x64), macOS (Apple Silicon) and Linux (x64, Flatpak):

* 📦 **[Download the latest release](https://github.com/Bluejanis/GeneralsX/releases/latest)**
* 🎮 **[Get the original game on Steam](https://store.steampowered.com/app/2732960/Command__Conquer_Generals_Zero_Hour/)** – Its game files are required
* 📖 **[Installation & Game Data Setup Guide](https://github.com/fbraz3/GeneralsX/wiki)**

> *Note: GeneralsX is an engine recreation and requires original game data files from a legitimate copy of Command & Conquer: Generals / Zero Hour (The First Decade, EA App, Steam, or retail CDs).*

### 🤝 Play Together
All players need the same release.

**Start a match**
1. Open **Multiplayer**, then **Online** to play over the internet, or **Network** to play on the same network.
2. The host creates a game.
3. The others join. If a player doesn't have the host's map, it is copied in the lobby.

**Save a match and continue it later**
1. Save the match in the quit menu.
2. The host creates a game and chooses the save with **Load Game**. Online, the lobby needs a password, otherwise the save is not copied to the other players.
3. The same players join and the host starts the match.

**If a player loses the connection**, the match is saved automatically with a name that starts with "Connection lost".
- **Network**: The host's lobby reopens with this save and the others join it automatically.
- **Online**: The host creates a new game with a password and chooses the save with **Load Game**.

The only exception to the same release: online, you can also play with [fbraz3's GeneralsX](https://github.com/fbraz3/GeneralsX) 1.5.0. Those players need to have the map already and can't continue saved matches.

### 📂 Asset Paths & Launcher Workspaces
GeneralsX automatically resolves game assets from multiple sources, preferring complete local workspaces (e.g., [GenHub](https://github.com/community-outpost/GenHub) profiles or portable setups) over the system registry. You can also specify asset paths explicitly:
* **Command-line**: Pass `-assetPath "<path>"` (and `-generalsAssetPath "<path>"` for base Generals data in Zero Hour).
* **Environment variables**: Set `CNC_GENERALS_ZH_PATH` and `CNC_GENERALS_PATH`.
* **Options.ini override**: Add `[Paths]` with `AssetPath = .\` and `GeneralsAssetPath = .\ZH_Generals\`.

See the [Running from a Launcher or Portable Workspace Guide](https://github.com/fbraz3/GeneralsX/wiki/How-to-Install-GeneralsX#running-from-a-launcher-or-portable-workspace) for complete details.

---

## 📱 Ecosystem & Community Ports

The flexibility and modern foundation of GeneralsX have enabled several community-driven ports across mobile and web platforms. Check out our **[Ecosystem & Community Ports discussion](https://github.com/fbraz3/GeneralsX/discussions/436)** to explore highlighted forks and community projects—or share one of your own!

---

## 🛠️ Building from Source

GeneralsX uses CMake with predefined presets for supported platforms:

```bash
# macOS (Apple Silicon)
cmake --preset macos-vulkan
cmake --build build/macos-vulkan --target z_generals

# Linux (x86_64)
cmake --preset linux64-deploy
cmake --build build/linux64-deploy --target z_generals
```

Generals and Zero Hour use a 30 Hz simulation by default. To build the experimental
60 Hz version in a separate directory, add the option when configuring CMake.

```sh
cmake --preset linux64-deploy -B build/linux64-60hz -DRTS_EXPERIMENTAL_60HZ_SIMULATION=ON
cmake --build build/linux64-60hz --target z_generals g_generals
```

The selected rate applies to new games and recordings. Multiplayer peers need matching
builds, including private GeneralsOnline games. LAN checks the rate when joining.
Saves require a build with the same simulation rate. Either build can play retail
30 Hz and same-edition 60 Hz replays. Playback selects the clock from the replay
header and restores the build default when the replay world closes. See the
[replay verification instructions](Tests/Replays/README.md).

For complete prerequisites, Docker workflows, and packaging guides, check the Wiki:
- 📖 [Building on macOS Guide](https://github.com/fbraz3/GeneralsX/wiki/Building-on-macOS)
- 📖 [Building on Linux Guide](https://github.com/fbraz3/GeneralsX/wiki/Building-on-Linux)

---

## 📜 Project Lineage & Credits

GeneralsX stands on the shoulders of the RTS community and open-source pioneers:

* **[Westwood Studios & EA](https://www.ea.com/)** for creating the Command & Conquer: Generals universe.
* **[TheSuperHackers](https://github.com/TheSuperHackers/GeneralsGameCode)** for foundational code modernization, stability fixes, and upstream preservation.
* **[fbraz3](https://github.com/fbraz3/GeneralsX)** for creating GeneralsX, the cross-platform port that this fork is based on.
* **[Fighter19](https://github.com/Fighter19) & [feliwir](https://github.com/feliwir)** for early reference work pioneering SDL3, DXVK, and OpenAL in Zero Hour.

---

## 💖 Contributing

- **[Contributing Guide](CONTRIBUTING.md)** – Contributions are welcome! Check our issues and pull request guidelines before opening a PR.

---

## 📄 License

See the [LICENSE](./LICENSE.md) file for details.  
*EA has not endorsed and does not support this product. Command & Conquer is a trademark of Electronic Arts Inc.*
