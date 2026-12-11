# Tactical Shooter Engine

A 128 Hz competitive tactical first-person shooter engine built from scratch in **C++20**, featuring deterministic client-side prediction, server-authoritative rollback netcode, JoltPhysics kinematic character movement, multi-pass `bgfx` rendering (Direct3D 11 / Vulkan), `RmlUi` HUD & menus, real-time `miniaudio` spatial audio, and a unified binary asset cooker.

---

## Table of Contents

- [Core Features](#core-features)
- [Architecture & Multithreading](#architecture--multithreading)
- [Tech Stack](#tech-stack)
- [Repository Layout](#repository-layout)
- [Building from Source](#building-from-source)
- [Cooking Assets & Shaders](#cooking-assets--shaders)
- [Running Server & Client](#running-server--client)
- [Controls & Keybindings](#controls--keybindings)
- [Console Commands & CVars](#console-commands--cvars)
- [Documentation](#documentation)

---

## Core Features

### 128 Hz Deterministic Simulation & Rollback Netcode
- **Fixed 128 Hz Tick Rate (`7.8125 ms`)**: Discrete simulation loop on both client and dedicated server.
- **Client-Side Prediction & Reconciliation**: Local inputs are predicted into a 256-slot ring buffer (`PredictionEngine`). Authoritative server snapshots trigger silent deterministic resimulation when position drift exceeds `0.01` units.
- **Bit-Exact State Verification**: 64-bit FNV-1a state hashing across simulation ticks (`StateVerification.hpp`) with guarded desync diff logging (`net_dumptick`).
- **Server-Authoritative Hitscan & Lag Compensation**: Parallax-corrected raycasts (`HitscanResolver`) backed by historical entity hitbox rewinding (`LagCompensator`).
- **Valve GameNetworkingSockets (GNS)**: UDP transport with packet sequence numbering, redundant input bundling, LAN server discovery (`LanDiscovery`), and built-in network condition emulation (`net_fakeping`, `net_fakeloss`).
- **Autonomous Bots**: Server-side bot simulation and pathing (`BotController`).

### Tactical Movement & Gunplay
- **Competitive Movement Kinetics**:
  - Heavy gravity ($g = 18.0\text{ m/s}^2$), responsive ground acceleration ($6.0\text{ m/s}^2$), crisp stopping friction ($\mu = 6.5$, stop speed $1.90\text{ m/s}$), and $6.5\text{ m/s}$ jump impulse.
  - Stance-capped ground speeds: **Run** $5.80\text{ m/s}$, **Walk** $3.10\text{ m/s}$, **Crouch** $1.95\text{ m/s}$.
  - Source/CS-style air acceleration wish-speed cap ($0.76\text{ m/s}$) preserving full horizontal momentum during mid-air crouch-jumps.
- **Two-Tier Gunplay Separation**:
  - *Deterministic Recoil*: Pattern-driven climb and sway driving camera aim-punch and viewmodel kick.
  - *Dynamic Inaccuracy*: Velocity-scaled spread cones with uniform 2D disc dispersion ($r = R\sqrt{\xi}$).
- **Arsenal**: `M4A1`, `AK12`, `Desert Eagle`, and `Korth` revolver (`WeaponSystem.hpp`).
- **Visual Ballistics Debugging**: Persistent 80 ms muzzle-to-impact bullet tracers (`r_drawbullettracer`) and 4.0 s 3D surface-normal impact markers (`r_drawbulletimpact`).

### Rendering (`bgfx`)
- **Cross-API Backends**: Direct3D 11/12 and Vulkan (SPIR-V) shader pipelines (`assets/shaders/`).
- **Multi-Pass Pipeline**:
  1. **Scene Pass**: World map geometry, static props, and remote player models (auto-normalized to `1.80 m` standing height).
  2. **Dedicated ViewModel Pass**: 60° FOV view-space weapon rendering with procedural sway, bobbing, and recoil kick.
  3. **Immediate 3D Debug Lines**: Zero-alloc pass for player OBB hitboxes, Jolt colliders, swept kinematic capsules, cyan server ghost capsules, tracers, and impact normals.
  4. **2D UI Pass**: Orthographic `RmlUi` rendering.
- **Runtime Graphics Controls**: Live toggling of MSAA (OFF–16x), Anisotropic Filtering (OFF–16x), Mipmaps, Frame Limiter (240 FPS / Unlimited), Borderless, and Exclusive Fullscreen.

### UI, Console & Telemetry (`RmlUi`)
- **Telemetry HUD** (`perf_metrics.rml`): 10 Hz throttled overlay showing FPS, 1% lows, frame-time phase breakdown, CPU/GPU latency, pure UDP RTT, and command-acknowledgment lead ticks.
- **Quake-Style Developer Console** (`~` / `console.rml`): Live log mirroring, 64-command history, auto-scrolling, and runtime CVar execution.
- **Settings & Debug Menu** (`ESC` / `menu_shell.rml`): Tabbed modal UI covering General, Video, Audio, Controls, Crosshair, Maps, Servers, and Debug (visualizers + network lag/loss sliders), plus a Buy Menu (`buy_menu.rml`).

### Real-Time Audio (`miniaudio`)
- Dedicated real-time audio mixer thread with a 128-voice pool and lock-free SPSC command queue (`AudioTypes.hpp`).
- Direct 2D stereo bypass for first-person weapon fire and 3D spatialization for world events.
- Real-time gunshot sound variation switching (`5.56 NATO`, `7.62x39`, `7.62x54R`, `.22 LR`).

---

## Architecture & Multithreading

The engine enforces strict zero-allocation hot paths (`Render`, `ProcessInput`, `UpdateSimulation`) and a 4-tier thread affinity model:

| Core | Thread | Responsibilities |
| :--- | :--- | :--- |
| **Core 0** | Main & Render | `SDL3` event polling, `bgfx` rendering, `RmlUi` UI & HUD |
| **Core 1** | Simulation Worker | Fixed 128 Hz `SimulationThread` producing double-buffered snapshots |
| **Core 2** | Audio Mixer | `miniaudio` real-time device callback (`THREAD_PRIORITY_TIME_CRITICAL`) |
| **Core 3..N** | Job System | Lock-free Chase-Lev work-stealing pool (`JobSystem`) for parallel asset loading & physics |

- **Lock-Free CVars** (`ConsoleVariables`): Atomic primitive loads and double-buffered strings with case-insensitive FNV-1a hashing for zero-mutex reads on 128 Hz hot paths.
- **Virtual File System** (`VirtualFileSystem`): Mounts cooked `.pak` archives (`base.pak`) alongside loose asset directories.

---

## Tech Stack

| Component | Library / Technology |
| :--- | :--- |
| **Language** | C++20 (`-Wall -Wextra -Wpedantic -Werror`) |
| **Graphics** | `bgfx`, `bx`, `bimg` |
| **Physics** | `JoltPhysics` |
| **Networking** | Valve `GameNetworkingSockets` (with `BCrypt` on Windows / `OpenSSL` on Unix) |
| **Windowing & Input** | `SDL3` |
| **UI** | `RmlUi` (FreeType + HarfBuzz) |
| **Audio** | `miniaudio` |
| **Assets & Math** | `cgltf`, `glm`, `stb`, `nlohmann/json`, `ozz-animation`, `VMA`, `volk` |
| **Build System** | CMake 3.24+ & Ninja |

---

## Repository Layout

```text
TacticalShooterGame/
├── CMakeLists.txt              # Root build configuration (simulation, server, client, AssetCooker, shaders)
├── CMakePresets.json           # Ninja Release ("default") & Ninja Debug ("ninja-debug") presets
├── docs/
│   ├── ASSET_PIPELINE.md       # Unified AssetCooker & .pak pipeline guide
│   └── MapFormat.md            # Map manifest (.json) & collision (.geom) format specification
├── assets/
│   ├── audio/sfx/              # Weapon gunshot SFX (.mp3)
│   ├── fonts/                  # RobotoMono Regular & Bold (.ttf)
│   ├── maps/                   # Source .glb maps (e.g. new_dust2.glb, de_dust2.glb) & textures
│   ├── models/                 # Source .glb character & weapon models (guns/, characters/)
│   ├── shaders/                # bgfx shader sources (.sc, varying.def.sc)
│   └── ui/                     # RmlUi templates & stylesheets (.rml, .rcss)
├── cmake/                      # Build version generation scripts
├── extern/                     # Third-party submodules (bgfx, Jolt, GNS, SDL3, RmlUi, etc.)
└── src/
    ├── core/                   # JobSystem, ConsoleVariables, GltfLoader, Logger, CrashHandler, VFS, LanDiscovery
    ├── simulation/             # 128 Hz SimulationThread, CollisionWorld, PlayerController, WeaponSystem
    ├── server/                 # ServerMain, HitscanResolver, LagCompensator, BotController, ServerConsoleInput
    ├── client/                 # ClientApp, PredictionEngine, NetworkClient, BgfxRenderer, AudioSystem, RmlUi UI
    └── tools/                  # AssetCooker, MapBaker, ModelBaker, PakTool
```

---

## Building from Source

### Prerequisites
- **CMake** 3.24+ and **Ninja**
- **C++20 Compiler**:
  - **Windows (MinGW-w64)**: GCC 14+ via MSYS2 (`C:/msys64/mingw64` is auto-added to `CMAKE_PREFIX_PATH` for static Protobuf/Abseil dependencies of GameNetworkingSockets).
  - **Windows (MSVC)**: Visual Studio 2022+ with C++20 support.
- All third-party libraries live in `extern/` and are linked statically.

> [!NOTE]
> On 64-bit Windows with MinGW/Clang, `CMakeLists.txt` intentionally disables AVX/AVX2 (`USE_AVX=OFF`, `USE_AVX2=OFF`, `USE_SSE4_2=ON`) and passes `-mstackrealign` to avoid GCC PR target/54412 stack misalignment crashes in `std::format` and JoltPhysics.

### Configure & Build (CMake Presets)

```powershell
# Configure (Release with Ninja -> build/)
cmake --preset default

# Build all targets (server, client, AssetCooker, and bgfx shaders)
cmake --build --preset default
```

For a debug build (`build-debug/`):

```powershell
cmake --preset ninja-debug
cmake --build --preset ninja-debug
```

Compiled binaries are output to `build/bin/` (`client.exe`, `server.exe`, `AssetCooker.exe`).

---

## Cooking Assets & Shaders

- **Shaders**: `compile_bgfx_shaders` runs automatically as a dependency of `client`, compiling `.sc` shaders into `assets/baked/shaders/dx11/` and `assets/baked/shaders/spirv/`.
- **Maps, Models, Audio & UI**: Run `AssetCooker` to bake raw `.glb` maps/models into `.bin`, `.tmdl`, `.thit`, and BC1/BC3 `.dds` textures, sync static assets, and package everything into `build/bin/paks/base.pak`:

```powershell
.\build\bin\AssetCooker.exe
```

You can optionally pass a custom output `.pak` path as the first argument.

---

## Running Server & Client

Start the dedicated server first, then launch one or more clients from `build/bin/`:

**Terminal 1 — Dedicated Server:**
```powershell
cd build\bin
.\server.exe
```

**Terminal 2 — Client:**
```powershell
cd build\bin
.\client.exe
```

---

## Controls & Keybindings

| Input | Action | Description |
| :--- | :--- | :--- |
| **`W` / `A` / `S` / `D`** | Movement | 8-directional tactical movement with counter-strafing |
| **`Space`** | Jump | $6.5\text{ m/s}$ jump impulse |
| **`Ctrl` / `C`** | Crouch / Duck | Posture transition with hull headroom check |
| **`Shift`** | Walk | Precision stealth walk ($3.10\text{ m/s}$) |
| **`Left Mouse`** | Fire | Primary weapon fire with recoil & audio dispatch |
| **`1` / `2` / `3` / `4`** | Select Weapon | `1`: M4A1, `2`: AK12, `3`: Desert Eagle, `4`: Korth |
| **`Right` / `Up`** | Cycle Gunshot SFX | Switch weapon audio variation (`5.56`, `7.62x39`, `7.62x54R`, `.22 LR`) |
| **`~`** | Developer Console | Toggle Quake-style RmlUi console |
| **`ESC`** | Settings Menu | Toggle tabbed settings & debug menu |
| **`V` / `F4`** | Freecam | Toggle 6-DOF noclip flight camera |
| **`H` / `F5`** | Reset Position | Teleport player to map center elevation |
| **`F1` / `F3`** | Frame Limiter | Toggle 240 FPS cap / Unlimited |
| **`F6`** | MSAA | Cycle OFF / 2x / 4x / 8x / 16x |
| **`F7`** | Anisotropic Filtering | Cycle OFF / 2x / 4x / 8x / 16x |
| **`F8`** | Mipmaps | Toggle texture mipmapping |
| **`F10`** | Borderless | Toggle borderless fullscreen window |
| **`F11` / `Alt+Enter`** | Fullscreen | Toggle exclusive fullscreen |

---

## Console Commands & CVars

Available in both the in-game developer console (`~`) and the headless server `stdin` prompt:

- `help` / `cvarlist` — List all registered CVars and commands.
- `find <pattern>` — Search CVars and commands by substring.
- `status` — Print server tick rate, connected clients, and network stats (server).
- `sv_cheats <0|1>` — Toggle cheat-protected CVars/commands.
- `net_fakeping <0–1000>` — Emulate round-trip latency in milliseconds.
- `net_fakeloss <0–100>` — Emulate packet loss percentage.
- `net_dumptick <0|1>` — Enable detailed per-tick state hash desync logging.
- `r_drawbullettracer <0|1>` — Toggle 3D bullet tracer beams.
- `r_drawbulletimpact <0|1>` — Toggle 3D bullet surface impact normal markers.
- `cl_shownetghost <0|1>` — Toggle cyan server-authoritative ghost capsule.
- `quit` / `exit` — Gracefully shut down the server.

---

## Documentation

- [Networking & Performance Engineering (`docs/NETWORKING_AND_PERFORMANCE.md`)](docs/NETWORKING_AND_PERFORMANCE.md) — 128 Hz rollback netcode, lag compensation, lock-free concurrency, zero-allocation hot paths, and frame-phase telemetry.
- [Asset Pipeline (`docs/ASSET_PIPELINE.md`)](docs/ASSET_PIPELINE.md) — `AssetCooker` workflow, baked directory structure, and `.pak` packaging.
- [Map Format Specification (`docs/MapFormat.md`)](docs/MapFormat.md) — JSON map manifest schema, entity types (`spawn_point`, `trigger_volume`, `pickup`, `static_prop`), and binary collision geometry.
