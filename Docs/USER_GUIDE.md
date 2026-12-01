# Naval Command: Multiplayer 3D Battleship — User Guide

## 1. Overview

**Naval Command** extends classic Battleship to **2–8 players** over **Peer-to-Peer (P2P)** networking with 3D ship visuals, animated explosions and sinking sequences, and procedural naval audio.

The project provides two build targets backed by a shared C++17 gameplay library (`Source\Battleship\Core`):
1. **Unreal Engine 5 Target (`Battleship.uproject`, UE 5.3–5.5+)** — Uses native Unreal Engine subsystems and network stacks:
   - **P2P Socket Mesh & Voice Relay (`Sockets`, `Networking`)**: `UBattleshipP2PSubsystem` and `UBattleshipVoiceAndPacketRelay` (`ISocketSubsystem`, `FSocket`, `FUdpSocketBuilder`, `FUdpSocketReceiver`, `FTcpListener`, `FMemoryReader`/`FMemoryWriter`).
   - **Online Sessions & Replication (`OnlineSubsystem`, `OnlineSubsystemNull`, `IpNetDriver`)**: `UBattleshipOnlineSessionSubsystem` (`IOnlineSessionPtr` LAN/P2P session hosting, discovery, and travel) + `ABattleshipGameMode`, `ABattleshipGameState`, `ABattleshipPlayerState`, and `ABattleshipPlayerController` (`DOREPLIFETIME` property replication and `Server`/`Client`/`NetMulticast` RPCs).
   - **Telemetry, Cloud & Persistence (`HTTP`, `Json`, `SaveGame`)**: `UBattleshipTelemetryService` (`FHttpModule` + `FJsonSerializer`) and `UBattleshipPersistenceService` (`USaveGame`, `IPlatformFile`, `FFileHelper`, `FArchive`).
   - **3D Actors, Procedural Audio & HUD**: `ABattleshipBoardActor`, `ABattleshipShipActor`, `ABattleshipExplosionActor`, `USoundWaveProcedural` 16-bit PCM naval sound playback, and `ABattleshipHUD` interactive `UCanvas` UI.
2. **Standalone Windows 3D Client (`BattleshipStandalone.exe`)** — Compiles directly with Visual Studio MSVC (`build.bat`), rendering via Direct3D 11 and Windows Multimedia Audio.

---

## 2. Building & Launching

### Building in Unreal Engine 5 (5.3–5.5+)
1. On a Windows PC with Unreal Engine 5.3, 5.4, or 5.5+ and Visual Studio 2022/2026 installed, clone this repository.
2. **From Unreal Editor / Visual Studio**:
   - Right-click `Battleship.uproject` and select **Generate Visual Studio project files**, or open `Battleship.uproject` directly in Unreal Editor and confirm building `Battleship`.
   - Build **Development Editor** (`Win64`) in `Battleship.sln` and press **Play (PIE)** (`ABattleshipGameMode` and `ABattleshipHUD` start automatically via `Config\DefaultEngine.ini`).
   - For multi-player testing on one machine in UE5, either launch multiple `-game` instances (`UnrealEditor.exe "%CD%\Battleship.uproject" -game -ResX=1280 -ResY=720 -WinX=40 -WinY=40`) and connect via the in-game P2P Lobby HUD, or set **Number of Players** to `2`–`8` under Unreal Editor **Play -> Multiplayer Options** (`Play As Listen Server`).
3. **From UnrealBuildTool Command Line**:
   ```bat
   "%UE_ROOT%\Engine\Build\BatchFiles\Build.bat" BattleshipEditor Win64 Development "%CD%\Battleship.uproject" -WaitMutex
   "%UE_ROOT%\Engine\Build\BatchFiles\Build.bat" Battleship Win64 Development "%CD%\Battleship.uproject" -WaitMutex
   ```

### Building Standalone Client (MSVC Only)
- Windows 10/11 (x64) with Visual Studio 2022 or 2026 (**Desktop development with C++**)
- Open `cmd.exe` or PowerShell in the repository root and run:

```bat
build.bat Release
```

Outputs are placed in `build\bin\`:
- `build\bin\BattleshipStandalone.exe` — Interactive 3D game client
- `build\bin\BattleshipTests.exe` — Automated 2–8 player rules & live UDP P2P mesh test suite

---

## 3. Extended Multiplayer Rules (2–8 Players)

Every commander fields a standard **5-ship fleet**:

| Ship Class | Length (Cells) | Role |
|------------|----------------|------|
| Carrier    | 5              | Flagship flattop |
| Battleship | 4              | Heavy artillery |
| Cruiser    | 3              | Escort warship |
| Submarine  | 3              | Stealth attack craft |
| Destroyer  | 2              | Fast patrol vessel |

The lobby leader can select among **three multiplayer rule modes** before starting:

### Mode A: Individual Grids — Classic
- Each player (2–8) deploys their 5 ships on their own `10x10` ocean grid.
- Turn order rotates sequentially through all surviving commanders (`Slot 1 -> Slot 2 -> ... -> Slot N`).
- On your turn, select any surviving opponent's grid (`1`–`8` or `Q`/`E` or click their tab at the top of the HUD) and fire **1 shot**.
- Your own 3D fleet is displayed on the left ocean while the currently targeted opponent's 3D grid is displayed on the right under fog-of-war.
- When all 5 ships of a commander are sunk, that commander is **Eliminated** (and may continue spectating). **Last surviving fleet wins.**

### Mode B: Individual Grids — Salvo
- Uses individual `10x10` grids per player, but on your turn you receive **1 shot per surviving ship in your own fleet** (starting at **5 shots per turn** and decreasing as you lose vessels).
- You may distribute your salvo shots across one opponent's grid or switch opponent tabs mid-turn to strike multiple rivals in a single turn.
- Encourages protecting your ships to preserve firepower while focusing down leading opponents.

### Mode C: Shared Ocean Arena
- All 2–8 commanders deploy into assigned starting sectors of **one large shared 3D ocean**:
  - **2–3 players**: `14x14` arena
  - **4–5 players**: `18x18` arena
  - **6–8 players**: `22x22` arena
- During Placement, your assigned deployment sector is highlighted on the ocean grid.
- During Battle, your own ships remain visible to you while all rival fleets are hidden beneath fog-of-war. Firing at any coordinate resolves against whichever rival ship occupies that cell (firing on your own ship coordinates is prevented).
- Whenever any ship is completely destroyed, its 3D hull surfaces at its true coordinates and plays the sinking animation for all peers. **Last surviving fleet wins.**

---

## 4. Peer-to-Peer (P2P) Networking Guide

Naval Command uses a **serverless UDP full-mesh** architecture:
- **Automatic Port Selection**: By default, a peer binds UDP port `27777`. If `27777` is already in use on the same PC, it automatically binds the next free port (`27778`–`27792`).
- **LAN & Same-PC Auto-Discovery**: Clicking **Scan LAN / Local** sends UDP discovery beacons across both the LAN broadcast address (`255.255.255.255:27770`) and localhost ports (`127.0.0.1:27777..27792`).
- **Full-Mesh Sync & Hostless Failover**: When joining any peer, the newcomer receives the complete peer endpoint table (`PeerListSync`) and connects directly to all active peers (`2–8`). The lowest-slot active human peer acts as deterministic coordinator; if that peer leaves or times out, leadership seamlessly transfers to the next peer.

### Playing 2–8 Players on a Single PC
1. Launch `build\bin\BattleshipStandalone.exe` two to eight times (or pass `--name Player1`, `--name Player2`, etc.).
2. In Window 1: choose a rule mode and click **Host New Lobby** (optionally click **+ Add AI Bot** to add bots).
3. In Windows 2..8: click **Scan LAN / Local**, click the discovered session in the list to join, and click **Toggle Ready**.
4. In Window 1: click **Start Match**.

### Playing Across Multiple Computers (LAN / VPN)
1. Ensure Windows Firewall allows UDP traffic on `27770` and `27777–27792` for `BattleshipStandalone.exe`.
2. Host clicks **Host New Lobby**.
3. Peers either click **Scan LAN / Local** or type `<HostIP>:27777` into the **Direct IP:Port** box and click **Join IP**.

### Command-Line Arguments
```text
BattleshipStandalone.exe [options]
  --name <callsign>            Set player callsign (default: Commander)
  --port <port>                Preferred UDP port (default: 27777)
  --host                       Immediately host a lobby on startup
  --mode <classic|salvo|arena> Initial rule mode when hosting
  --bots <0..7>                Add N AI bot opponents automatically when hosting
  --join <ip[:port]>           Immediately join a remote peer on startup
  --smoke-test                 Run automated 3D render/audio/P2P verification and exit
```

---

## 5. Controls & Interface

### Lobby Phase
- **Mouse Click**: Interact with buttons, edit Callsign or Direct IP box, select discovered sessions, toggle Ready, add bots, or start match.
- **Enter**: Toggle Ready.
- **T**: Open chat input (`Enter` to send, `Esc` to cancel).

### Fleet Placement Phase
- **Mouse Move**: Preview 3D ship placement on your ocean grid / sector.
- **Left Click**: Place current ship (`Carrier` -> `Battleship` -> `Cruiser` -> `Submarine` -> `Destroyer`).
- **R** or **Right Click**: Rotate ship (`Horizontal` / `Vertical`).
- **A**: Auto-place entire 5-ship fleet randomly.
- **C**: Clear placed ships and restart placement.
- **F5 / F9**: Save or load local fleet preset (`Presets\default.flt`).
- **Enter**: Confirm and lock in fleet once all 5 ships are placed.

### Battle Phase
- **Left Click on Target Grid**: Fire artillery shot at hovered cell during your turn.
- **1 – 8** or **Q / E**: Switch targeted opponent grid (in Individual Classic / Salvo modes).
- **Right-Mouse Drag** or **Arrow Keys**: Orbit 3D camera yaw and pitch.
- **Mouse Wheel** or **+ / -**: Zoom 3D camera in/out.
- **Home**: Reset camera view.
- **M**: Mute / unmute audio.
- **T**: Send P2P chat message to all peers.

---

## 6. 3D Visuals & Audio Cues

- ** Visual Effects**:
  - **Artillery Projectile**: Parabolic 3D shell arc from shooter to target coordinate.
  - **Miss**: White/cyan 3D water column, arcing droplets, ripple ring, and floating white buoy marker.
  - **Hit**: Expanding fiery 3D explosion sphere, shockwave ring, ballistic debris cubes, dynamic orange point-light flash, camera shake, and red marker buoy.
  - **Ship Sunk**: Hull surfaces through fog-of-war, lists ~32°, pitches ~25° bow-down, and submerges beneath the animated waves while trailing smoke plumes.
- **Generated Audio (`Content\Audio\*.wav`)**:
  - `cannon_fire.wav` (shot fired), `water_splash.wav` (miss), `explosion_hit.wav` (hit), `ship_sinking.wav` (vessel sunk), `sonar_ping.wav` (turn/lobby cue), `victory_fanfare.wav` / `defeat_horn.wav` (match end), and looping `ocean_ambient.wav`.

---

## 7. Troubleshooting

- **No sessions appear when clicking Scan LAN**: Verify peers are on the same subnet or connect directly using `<HostIP>:27777` in the **Direct IP:Port** box.
- **Audio silent on Remote Desktop / VM**: If no audio output endpoint is active, the client automatically runs in silent fallback mode without interrupting gameplay.
- **Regenerating 3D & Audio Assets**: Run `python Tools\GenerateAssets.py` at any time to rebuild all `.obj` meshes and `.wav` files deterministically.
