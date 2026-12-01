# Naval Command: Multiplayer 3D Battleship

A 2–8 player Peer-to-Peer (P2P) 3D Naval Battleship game built in **Unreal Engine 5 (5.3–5.5+)** (`Battleship.uproject`) alongside a shared C++17 gameplay core and standalone Direct3D 11 Windows target.

## Key Features

- **Native Unreal Engine 5 Architecture (`Source/Battleship/UE5`)**:
  - **UE5 P2P Socket Mesh (`Sockets` & `Networking`)**: `UBattleshipP2PSubsystem` and `UBattleshipVoiceAndPacketRelay` use `ISocketSubsystem`, `FSocket`, `FUdpSocketBuilder`, `FUdpSocketReceiver`, `FTcpListener`, and `FMemoryReader`/`FMemoryWriter` for 2–8 peer UDP discovery, full-mesh synchronization, leader failover, and voice/tactical frame relay.
  - **UE5 Online Sessions & Replication (`OnlineSubsystem` & `NetDriver`)**: `UBattleshipOnlineSessionSubsystem` (`IOnlineSessionPtr` LAN/P2P session advertise, search, join, and travel) paired with `ABattleshipGameMode`, `ABattleshipGameState`, `ABattleshipPlayerState`, and `ABattleshipPlayerController` (`DOREPLIFETIME` replication and `Server`/`Client`/`NetMulticast` RPCs).
  - **UE5 Cloud, Telemetry & Persistence (`HTTP`, `Json`, `SaveGame`)**: `UBattleshipTelemetryService` (`FHttpModule` + `FJsonSerializer` match reporting and cloud presets) and `UBattleshipPersistenceService` (`USaveGame`, `IPlatformFile`, `FArchive` replay/preset serialization, and network diagnostics).
  - **UE5 3D Actors, Procedural Audio & Interactive HUD**: `ABattleshipBoardActor`, `ABattleshipShipActor`, `ABattleshipExplosionActor`, `USoundWaveProcedural` 44.1 kHz naval audio playback, and `ABattleshipHUD` clickable `UCanvas` 2–8 player lobby, placement, battle, and scoreboard panels.
- **Extended Multi-Player Battleship Rules (2–8 Players)**:
  - **Individual Grids (Classic)**: Each commander deploys 5 ships on a `10x10` ocean grid; select any surviving rival's board on your turn and fire 1 shot.
  - **Individual Grids (Salvo)**: Fire one shot per surviving ship in your fleet each turn (`5` shots down to `1`).
  - **Shared Ocean Arena**: All 2–8 fleets deploy into sectors of a single scaled ocean (`14x14` to `22x22`) under fog-of-war; last fleet standing wins.

## Building with Unreal Engine 5 (5.3–5.5+)

### Option A: Unreal Editor / Visual Studio
1. Right-click `Battleship.uproject` and select **Generate Visual Studio project files** (or run Unreal's `GenerateProjectFiles.bat`).
2. Open `Battleship.sln` in Visual Studio and build **Development Editor** (`Win64`), or open `Battleship.uproject` directly in Unreal Editor.
3. Press **Play (PIE)** (set *Number of Players* to `2`–`8` in PIE Play Settings, or launch standalone instances) — `ABattleshipGameMode` and `ABattleshipHUD` load automatically.

### Option B: UnrealBuildTool Command Line
```bat
"%UE_ROOT%\Engine\Build\BatchFiles\Build.bat" BattleshipEditor Win64 Development "%CD%\Battleship.uproject" -WaitMutex
"%UE_ROOT%\Engine\Build\BatchFiles\Build.bat" Battleship Win64 Development "%CD%\Battleship.uproject" -WaitMutex
```

## Quick Start (Standalone MSVC Build)

```bat
build.bat Release
build\bin\BattleshipStandalone.exe
build\bin\BattleshipTests.exe
```

See [Docs/USER_GUIDE.md](Docs/USER_GUIDE.md) for complete gameplay rules, UE5 subsystem architecture, controls, and multi-instance P2P setup.

