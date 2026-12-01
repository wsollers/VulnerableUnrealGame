# Naval Command: Multiplayer 3D Battleship

A 2–8 player Peer-to-Peer (P2P) 3D Naval Battleship game built with a shared C++17 gameplay and full-mesh networking core, supporting both **Standalone Direct3D 11 (MSVC)** execution and **Unreal Engine 5.4+** (`Battleship.uproject`).

## Key Features

- **2 to 8 Players**: Mix human peers and tactical AI bots in any combination from 2 up to 8 commanders.
- **Serverless Peer-to-Peer Mesh**: UDP LAN/localhost auto-discovery, direct `IP:Port` join, full-mesh state synchronization, P2P chat, and automatic leader failover if a peer disconnects.
- **Extended Multi-Player Battleship Rules**:
  - **Individual Grids (Classic)**: Each player commands a `10x10` ocean grid with 5 ships; choose any surviving opponent's board on your turn and fire 1 shot.
  - **Individual Grids (Salvo)**: Fire one shot per surviving ship in your fleet each turn (`5` shots down to `1`).
  - **Shared Ocean Arena**: All 2–8 fleets deploy into sectors of a single scaled ocean (`14x14` to `22x22`) under fog-of-war; last fleet standing wins.
- **3D Static Meshes & Animations**: Generated 3D naval vessels (`Carrier`, `Battleship`, `Cruiser`, `Submarine`, `Destroyer`), animated ocean waves, parabolic artillery shells, water splashes, 3D fireball/debris explosions, and pitching/rolling ship-sinking animations.
- **Generated Naval Audio**: Synthesized 16-bit PCM `.wav` sound effects for cannon fire, water splashes, hull explosions, sinking vessels, sonar pings, victory/defeat horns, and looping ocean surf.

## Quick Start (Local MSVC Build)

```bat
build.bat Release
build\bin\BattleshipStandalone.exe
```

To run the automated 2–8 player unit and live UDP P2P test suite:

```bat
build\bin\BattleshipTests.exe
```

See [Docs/USER_GUIDE.md](Docs/USER_GUIDE.md) for complete gameplay rules, controls, multi-instance P2P setup, and Unreal Engine 5 instructions.

