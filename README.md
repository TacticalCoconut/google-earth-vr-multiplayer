# Google Earth VR Multiplayer (`google-earth-vr-multiplayer`)

Real-time **6DoF VR Multiplayer**, **Global Voice Chat**, **X-Ray Planetary Vision**, and an **In-Game 3D VR Session & Moderation Menu** for **Google Earth VR** (`Earth.exe`).

[![Release](https://img.shields.io/badge/release-v1.0.0-00d2ff?style=flat-square)](https://github.com/YOUR_GITHUB_USER/google-earth-vr-multiplayer/releases)
[![Platform](https://img.shields.io/badge/platform-Windows%20x64%20%7C%20SteamVR-blue?style=flat-square)](https://store.steampowered.com/app/348250/Google_Earth_VR/)
[![License: MIT](https://img.shields.io/badge/license-MIT-green?style=flat-square)](LICENSE)

---

## Cinematic In-Game Trailer & Screenshots

🎬 **[Watch the Full 35-Second In-Game Showcase Trailer (`EarthVR_Multiplayer_Showcase.mp4`)](EarthVR_Multiplayer_Showcase.mp4)**

### Act I — The Player Experience: Multi-Scale Co-Op Flight, Global Voice Chat & X-Ray Vision
![Co-Op Exploration, Voice Chat & X-Ray Vision](showcase_vr_avatars_xray.png)
*Fly together over 3D San Francisco Bay: `Nova_Explorer` (`[MIC]`, cyan floating VR headset & controllers with glowing voice-reactive visor eye-lights) glides alongside you at Titan scale ($4,500\times$), `Celeste_VR` (`[MIC]`, purple floating VR headset & controllers) explores the bay at $2,700\times$ scale, and `Atlas_Giant` ($6,800\text{ km}$ away on the opposite side of the Earth) is visible right through the curvature of the planet via the holographic X-Ray shader.*

### Act II — In-Game 3D VR Menu, Session Browser, Password Keypad, Kick & Ban
| Public Session Browser (`[FIND SESSIONS]`) | 3D VR Password Keypad (`[HOST W/ PASS]`) |
| :---: | :---: |
| ![Public Session Browser](showcase_vr_browser.png) | ![3D VR Password Keypad](showcase_vr_password.png) |
| **Active Server: `[LOCKED]`, `[KICK]` & `[BAN]`** | **Persistent Ban List & `[UNBAN]`** |
| ![Active Server Kick & Ban](showcase_vr_hosting_kick_ban.png) | ![Ban List & Unban](showcase_vr_banlist_unban.png) |

---

## Key Features

### 1. True Planetary & Multi-Scale 6DoF Synchronization (`64-bit double` Keyhole Space)
- Hooks `Earth.exe`'s internal `vr::GeoWidgetImpl` / `TransformManager` (`Sim3d start_space_from_keyhole_space_`) and `CompositorImpl::RenderForeground`.
- Transforms your VR Headset (HMD) and both 6DoF VR hand controllers from local room-scale Start Space into Earth-Centered, Earth-Fixed **Keyhole Space** ($R_{\text{earth}} = 6,371,010\text{ m}$) in full 64-bit `double` precision.
- Converts remote friends from Keyhole Space into your local Start Space with exact relative scale:
  $$\text{scale}_{B \to A} = s_A \cdot \text{viewer\_scale}_B = \frac{\text{viewer\_scale}_B}{\text{viewer\_scale}_A}$$
- Whether a friend is human-sized ($1\times$) standing on a street corner, city-sized ($18\times$), or a giant ($1,000,000\times$) in orbit on the opposite side of the globe, their position, orientation, and size match their exact Earth-relative scale with zero 32-bit float jitter.

### 2. Always See Your Friends — Holographic X-Ray Vision Through the Earth
- Friends located behind the horizon or on the opposite side of the planet are automatically detected via analytical sphere-ray intersection (`IsOccludedByEarthSphere`) and rendered with a glowing holographic **X-Ray shader**, distance readout, and scale tag so you never lose track of your party.

### 3. Hybrid Proximity (Directional 3D Stereo) $\to$ Global Low-Latency Voice Chat
- Captures microphone audio (`16 kHz` mono low-latency IMA-ADPCM over Steam P2P & UDP) and outputs stereo audio (`2 channels, 16 kHz`) with automatic distance-based spatial blending in VR room space:
  - **Close Range ($\le 8\text{ m}$ in VR space — Directional Proximity Chat)**: Full 3D directional stereo panning (constant-power interaural level difference based on your VR headset orientation) with natural proximity distance attenuation and front/back head-shadowing.
  - **Transition Zone ($8\text{ m} \dots 25\text{ m}$)**: Smooth Hermite interpolation (`smoothstep`) that gradually blends directional proximity audio into centered global comms as friends fly further away.
  - **Far Range ($\ge 25\text{ m}$ — Globally-Audible Chat)**: Seamlessly becomes clear, centered, constant-volume global voice chat so you can talk effortlessly even when exploring opposite sides of the planet.
- Displays a real-time audio-reactive **Voice Halo** and visor eye-lights on speaking players' VR headsets, plus a live **`[MIC]`** indicator on their floating nametag (`F9` or menu button to mute/unmute).

### 4. Location Pinging & Instant Planetary Teleportation (To Friends or Pinged Locations)
- **Ping without opening a menu**: Hold **A/X** on your controller and point at the Earth — your aim line and target dot appear (and light up for your friends) — then let go to drop the ping there, with a short controller vibration. Pointing at the sky and letting go cancels. **Pull the trigger while holding A/X** to teleport straight to the latest ping instead. The button is set by `PingButton` under `[Controls]` in `earthvr_mp.ini`.
- **Friends' pointer lines**: Every friend's controllers show a faint line to where they're pointing on the Earth, turning bright with a target dot while they aim a ping. Toggle with **`F10`** or **`[F10 LINES]`** on the menu (`ShowPointerLines` in `earthvr_mp.ini`).
- **3D Location Ping Beacons (`[F2] PING LOCATION`)**: Point your 6DoF VR controller (or HMD gaze) at any spot on the Earth and press **`F2`** (or click **`[F2] PING LOCATION`** on the 3D VR menu) to broadcast an exact 64-bit ECEF Keyhole-Space waypoint (`kPacketPing`) to everyone in the session. Pings render in 3D space as a pulsing gold beacon with latitude/longitude, distance, and X-Ray visibility through the planet.
- **Teleport to Any Friend (`[TP]` / `[TELEPORT]`)**: Click **`[TP]`** / **`[TELEPORT]`** next to any connected player on the in-game 3D VR `MULTIPLAYER` menu to warp directly to their exact planetary coordinates, viewer scale, and local horizon orientation.
- **Teleport to Pinged Locations (`[F3] TP TO PING`)**: Press **`F3`** (or click **`[F3] TP PING`** on the 3D VR menu) to immediately teleport your Google Earth VR view (`TransformManager::SetStartFromKeyhole` + `GeoWidgetImpl::UpdateView`) to the latest pinged location or active friend.

### 5. In-Game 3D VR `MULTIPLAYER` Menu, Safety & Moderation
- **Public Session Browser (`[FIND SESSIONS]`)**: Discover open Steam lobbies worldwide with live player counts and `[OPEN]` / `[PW]` badges, and join with a single VR controller trigger click. Sessions hosted by your Steam friends are listed first and tagged `[FRIEND]`.
- **Play with Steam friends over the internet (no LAN, no Hamachi)**: Sessions are Steam lobbies and all traffic goes through Steam P2P (with Valve's relay as fallback), so no port forwarding or virtual LAN is needed. One player clicks **`[START SERVER]`**; friends either click **`[FIND SESSIONS]`** and pick the `[FRIEND]` row, or right-click the host in the Steam friends list and choose **Join Game** (or accept a Steam invite) — this works even if Google Earth VR isn't running yet.
- **3D VR Password Keypad (`[HOST W/ PASS]`)**: Point and click with your VR controller laser to set or enter a session password, backed by salted **SHA-256 challenge-response authentication** and 64-bit session tokens.
- **Valve SDR Relay Privacy**: Automatically enables `k_nSteamNetworkingConfig_IP_AllowWithoutAuth = 0` so peer-to-peer traffic is routed through Valve's Steam Datagram Relay (SDR) network without exposing player IP addresses.
- **Session Lock (`[LOCKED: YES/NO]`)**: Lock an active session at any time to block new join requests while keeping current friends connected.
- **Separate `[KICK]` vs. `[BAN]` + `[UNBAN]`**:
  - **`[KICK]`**: Immediately disconnects a player from the current session without adding them to the ban list (they can rejoin or join future sessions).
  - **`[BAN]`**: Disconnects the player and records their 64-bit ID in the persistent ban list (`earthvr_mp_bans.txt`), blocking all future join attempts until unbanned.
  - **`[BANS (N)]` $\to$ `[UNBAN]`**: View banned players in-game and restore access with a single click.

---

## Quick Installation (1-Click Standalone Installer)

![Standalone Installer](showcase_installer_install.png)

1. Download **`EarthVR_Multiplayer_Installer.exe`** from the [**Releases**](https://github.com/YOUR_GITHUB_USER/google-earth-vr-multiplayer/releases) page.
2. Launch **`EarthVR_Multiplayer_Installer.exe`**:
   - Automatically scans Windows Registry and all Steam library folders (`libraryfolders.vdf`) to locate your `Google Earth VR` (`Earth.exe`) directory.
   - Click **INSTALL MULTIPLAYER** to deploy `version.dll`, `steam_api64.dll`, `steam_appid.txt`, and `earthvr_mp.ini`.
   - Re-running the installer when already installed provides one-click **REINSTALL / UPDATE** and **UNINSTALL MOD** buttons.

### VR Controls & Desktop Hotkeys
- **VR Controller Menu Button** (or **`TAB`** / **`F4`** on keyboard): Open/close the floating 3D VR `MULTIPLAYER` menu in front of your headset.
- **VR Controller Trigger** (or **Left Mouse Click**): Click buttons on the 3D VR menu with the laser pointer.
- **Hold A/X, point, release**: Ping the spot on Earth your controller points at, no menu needed (button configurable via `[Controls] PingButton`).
- **Hold A/X + pull the trigger**: Teleport to the latest ping.
- **`F2`** (or **`[F2] PING LOCATION`** button): Ping the location on Earth aimed at by your VR controller or headset gaze.
- **`F3`** (or **`[F3] TP PING`** / **`[TP]`** button): Teleport to the latest pinged location (or connected player).
- **`F5`**: Toggle 3D VR Avatars
- **`F6`**: Toggle X-Ray Vision Through Earth
- **`F7`**: Toggle Floating Nametags & Distance Markers
- **`F8`**: Cycle Solo Simulated Friend Test Bot (`Off` $\to$ `Opposite-Side Giant` $\to$ `Same-Scale Friend` $\to$ `Human-Scale in Paris`)
- **`F9`**: Toggle Microphone Mute
- **`F10`**: Toggle Friends' Pointer Lines

---

## Building from Source

### Prerequisites
- Windows 10/11 x64
- Visual Studio 2022 or 2026 (MSVC C++17 toolset)

### Build & Run Verification Suite
```bat
build.bat
```
Running `build.bat` performs 5 automated steps:
1. Compiles `build\version.dll` (the proxy DLL & OpenGL 3.3 / OpenVR hook).
2. Compiles `build\test_multiplayer.exe`.
3. Runs the automated verification suite (64-bit Keyhole transforms, IMA-ADPCM voice SNR, SHA-256 password authentication, anti-spoofing, session lock, separate kick vs. ban, and unban verification).
4. Packs `version.dll` and `steam_api64.dll` into `installer\embedded_payload.h`.
5. Compiles `EarthVR_Multiplayer_Installer.exe` (`build\EarthVR_Multiplayer_Installer.exe`) and runs `--self-test`.

---

## License

Released under the [MIT License](LICENSE).
