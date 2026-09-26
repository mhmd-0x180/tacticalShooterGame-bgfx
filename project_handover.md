# Tactical Shooter - Complete & Exhaustive Project Handover

**Project Directory**: `C:\Users\PC\Desktop\bgfx_shit\bgfx_swap\TacticalShooterGame`  
**Target Specifications**: 128 Hz Competitive Tactical FPS Engine  
**Core Technologies**: C++20, bgfx Graphics Engine (Direct3D 11/12, Vulkan, OpenGL), JoltPhysics, Valve GameNetworkingSockets (GNS), SDL3, miniaudio, RmlUi, MinGW-w64 (GCC 14+), CMake 3.25+, Ninja.

---

## Table of Contents
1. [Project Overview & Core Systems](#1-project-overview--core-systems)
2. [Project Objectives & Core Engineering Goals](#2-project-objectives--core-engineering-goals)
3. [Step-by-Step Guide to Build and Run the Game](#3-step-by-step-guide-to-build-and-run-the-game)
4. [In-Game Controls & Keybindings Reference](#4-in-game-controls--keybindings-reference)
5. [Directory Layout & File Reference](#5-directory-layout--file-reference)
6. [Core Architectural Rules & Engineering Guidelines](#6-core-architectural-rules--engineering-guidelines)
   - [6.1 Build & Autonomous Execution Policy](#61-build--autonomous-execution-policy)
   - [6.2 128 Hz Simulation & Hot-Path Invariants](#62-128-hz-simulation--hot-path-invariants)
   - [6.3 Zero-Allocation & Memory Management Rules](#63-zero-allocation--memory-management-rules)
   - [6.4 bgfx Renderer & Shaders Architecture](#64-bgfx-renderer--shaders-architecture)
   - [6.5 MinGW-w64 Windows x64 ABI & AVX Alignment Rules](#65-mingw-w64-windows-x64-abi--avx-alignment-rules)
   - [6.6 RmlUi Integration & Thread Safety Rules](#66-rmlui-integration--thread-safety-rules)
   - [6.7 Logging, Diagnostics & Error Handling Guidelines](#67-logging-diagnostics--error-handling-guidelines)
   - [6.8 SDL3 Input & Modal Capture Guidelines](#68-sdl3-input--modal-capture-guidelines)
   - [6.9 Compiler Warning Standards (-Werror Policy)](#69-compiler-warning-standards--werror-policy)
   - [6.10 4-Tier Multithreading & Core Affinity Rules](#610-4-tier-multithreading--core-affinity-rules)
   - [6.11 Real-Time Audio Callback Constraints](#611-real-time-audio-callback-constraints)
   - [6.12 Client-Side Prediction, Server Reconciliation & Network Simulation](#612-client-side-prediction-server-reconciliation--network-simulation)

---

## 1. Project Overview & Core Systems

### 1.1 Architecture
- **128 Hz Simulation Loop**: Fixed-rate discrete tick rate ($7.8125\text{ ms}$) for high-fidelity competitive projectile physics and client-side movement prediction with bit-exact hash verification.
- **bgfx Cross-Platform Rendering Backend**:
  - High-performance Direct3D 11/12 and Vulkan rendering pipeline (`BgfxRenderer.cpp`).
  - Consumes `core::LoadedModel` (`GltfLoader.cpp`) directly for 3D world maps, viewmodels, and remote player characters.
  - Multi-pass rendering: Scene Pass, Dedicated 60° FOV ViewModel Pass (weapon model with procedural sway/bobbing/recoil kick), and 2D RmlUi UI Pass.
  - Immediate-mode 3D debug line visualizer for player OBB hitboxes, Jolt physics colliders, swept kinematic capsules, cyan server ghost capsules, and persistent bullet tracers.
- **Physics**: Multi-threaded rigid body and kinematic character queries powered by JoltPhysics (`CollisionWorld.cpp`).
- **Networking**: Client-server architecture built on Valve's GameNetworkingSockets (GNS) with UDP protocol, packet sequence numbering, redundant input bundling, and global simulated network condition emulation (`net_fakeping`, `net_fakeloss`).
- **Audio Subsystem**: Dedicated Core 2 miniaudio engine (`AudioSystem.cpp`) with lock-free SPSC command queue, 128-voice mixer pool, 3D spatialization, and hot-swappable weapon gunshot sound variations.
- **Windowing/Input**: SDL3 providing raw relative mouse input motion and responsive window event dispatching.
- **High-Performance Lock-Free CVar Architecture**: Zero-mutex, zero-allocation reads on 128 Hz hot paths with atomic storage, double-buffered string storage, and case-insensitive FNV-1a hashing (`ConsoleVariables.cpp`).
- **In-Game Developer Console Overlay**: Drop-down Quake-style developer terminal (`~`) backed by RmlUi with live log mirroring, 64-command history, and auto-scrolling (`ClientConsoleOverlay.cpp`).
- **ESC Settings & Debug Menu**: Full-featured tabbed modal menu (Video, Audio, Controls, Game, Network, Debug) built with RmlUi (`MenuSystem.cpp`).
- **Real-Time Telemetry HUD**: 10 Hz throttled HUD overlay displaying FPS, 1% Lows, frame time, phase breakdown, CPU/GPU latency, network status, lead ticks, and navigation vectors (`TelemetryHUD.cpp`).

---

## 2. Project Objectives & Core Engineering Goals

The mission of this project is to build a tournament-grade, competitive tactical first-person shooter engine from scratch in modern C++20, matching the mechanical precision of Counter-Strike 2 and Valorant without third-party engine bloat.

### 2.1 Competitive Gameplay & Kinematic Movement Goals
- **Tactical Movement Kinetics**:
  - **Gravity**: Heavy, authentic gravitational acceleration ($g = 18.0\text{ m/s}^2$) eliminating floaty "moon jump" feel.
  - **Ground Acceleration**: Responsive, immediate directional changes ($a = 6.0\text{ m/s}^2$) for snappy A-D counter-strafing.
  - **Ground Friction**: Strong, grounded stopping friction ($\mu = 6.5$) with crisp stop speed threshold ($v_{\text{stop}} = 1.90\text{ m/s}$) to prevent rubbery sliding/skating.
  - **Jump Impulse**: Snappy vertical jump ($v_{\text{jump}} = 6.5\text{ m/s}$, $\approx 0.72\text{ m}$ apex) with rapid liftoff and quick landing.
  - **Pacing**: Max run speed $5.80\text{ m/s}$ (~20.8 km/h), walk speed $3.10\text{ m/s}$ (~11.1 km/h), crouch speed $1.95\text{ m/s}$ (~7.0 km/h).
- **Two-Tier Gunplay Separation**:
  - *System A (Deterministic Recoil):* Learnable, pattern-driven climb and sway that drives visible camera aim-punch and viewmodel kick.
  - *System B (Dynamic Inaccuracy):* Velocity-scaled spread cones generating uniform 2D disc dispersion ($r = R\sqrt{\xi}$), decoupled from camera orientation.
- **Fair Hitscan Validation**: Parallax-corrected bullet paths from weapon muzzle to true impact points, backed by server-side lag compensation and historical hitbox rewinding.

### 2.2 Core Technical & Performance Goals
- **Strict 128 Hz Deterministic Simulation:** Maintain an uncompromising $7.8125\text{ ms}$ fixed tick on both client and dedicated server.
- **Zero-Allocation Hot Paths:** Eliminate all runtime heap allocations (`malloc`, `new`, dynamic container resizing) inside tick simulation, rendering loops, and netcode dispatch.
- **Low-Latency Rollback Netcode:** Server-authoritative architecture built on Valve's GameNetworkingSockets. The client optimistically predicts local actions, cleanly reconciles against authoritative snapshots, and resimulates mispredicted ticks silently without I/O blocking.

---

## 3. Step-by-Step Guide to Build and Run the Game

Open PowerShell in `C:\Users\PC\Desktop\bgfx_shit\bgfx_swap\TacticalShooterGame`:

### Step 1: Compile the Project
```powershell
cmake --build build --config Release
```
*(Assets from `assets/` and shaders from `shaders/` are automatically synchronized to the runtime output directory `bin/` by CMake).*

### Step 2: Run Server First, Then Client
**Terminal 1 (Dedicated Server):**
```powershell
cd C:\Users\PC\Desktop\bgfx_shit\bgfx_swap\TacticalShooterGame\bin
.\server.exe
```

*Headless Server Stdin Console Commands:*
- **`help`** or **`cvarlist`**: List all registered CVars and console commands.
- **`find <pattern>`**: Search for CVars or commands matching a substring.
- **`status`**: Print server tick rate, connected client counts, and network statistics.
- **`sv_cheats [0|1]`**: Enable or disable cheat-protected commands and CVars.
- **`<cvar_name> <value>`**: Set any CVar dynamically at runtime (e.g. `cl_shownetghost 1`, `net_fakeping 50`).
- **`quit`** or **`exit`**: Gracefully shutdown the server and unblock background threads.

**Terminal 2 (Client 1) & Terminal 3 (Client 2):**
```powershell
cd C:\Users\PC\Desktop\bgfx_shit\bgfx_swap\TacticalShooterGame\bin
.\client.exe
```

---

## 4. In-Game Controls & Keybindings Reference

| Key / Input | Action / System | Description |
| :--- | :--- | :--- |
| **`W` / `A` / `S` / `D`** | Movement | Snappy 8-directional tactical walk & run with instant counter-strafing |
| **`Space`** | Jump | Crisp $6.5\text{ m/s}$ jump impulse with heavy gravity recovery |
| **`Ctrl` / `C`** | Duck / Crouch | Smooth posture transition with hull headroom verification |
| **`Shift`** | Walk | Precision stealth walking mode ($3.10\text{ m/s}$) |
| **`Left Mouse Button`** | Weapon Fire | Semi-auto / Automatic primary fire with viewmodel recoil & sound dispatch |
| **`←` / `→` / `↑` / `↓`** | **SFX Sound Switcher** | Cycle weapon gunshot sounds in real time (`5.56 NATO`, `7.62x39`, `7.62x54R`, `.22 LR`) with instant audio preview |
| **`~`** (Tilde / Grave) | Developer Console | Toggle Quake-style drop-down developer console with command history |
| **`ESC`** | Settings / Debug Menu | Toggle full RmlUi settings menu (Video, Audio, Controls, Game, Network, Debug) |
| **`V` / `F4`** | Freecam Toggle | Switch between 6-DOF Noclip flight camera and Kinematic Player physics |
| **`H` / `F5`** | Teleport | Instantly reset player position to map center elevation |
| **`F1` / `F3`** | Frame Limiter | Toggle between 240 FPS limiter and UNLIMITED FPS |
| **`F6`** | MSAA | Cycle MSAA modes (OFF, 2x, 4x, 8x, 16x) |
| **`F7`** | Anisotropic Filtering | Cycle Anisotropic Filtering (OFF, 2x, 4x, 8x, 16x) |
| **`F8`** | Mipmaps | Toggle texture mipmapping (ON / OFF) |
| **`F10`** | Borderless Window | Toggle Borderless Fullscreen mode |
| **`F11`** / **`Alt+Enter`** | Fullscreen | Toggle Exclusive Fullscreen mode |

---

## 5. Directory Layout & File Reference

```
TacticalShooterGame/
├── CMakeLists.txt                         # Root CMake configuration (bgfx, Jolt, GNS, miniaudio, SDL3, RmlUi)
├── assets/
│   ├── audio/
│   │   └── sfx/
│   │       ├── 556 Single MP3.mp3         # 5.56 NATO rifle gunshot audio
│   │       ├── 762x39 Single MP3.mp3       # 7.62x39 Soviet assault rifle gunshot audio
│   │       ├── 762x54r Single MP3.mp3      # 7.62x54R heavy caliber gunshot audio
│   │       └── 22LR Single MP3.mp3        # .22 LR pistol/plinking pop gunshot audio
│   ├── fonts/
│   │   ├── RobotoMono-Regular.ttf         # Monospace font for telemetry HUD & console
│   │   └── RobotoMono-Bold.ttf            # Bold monospace font variant
│   ├── maps/
│   │   └── new_dust2.glb                  # Complete Dust II map mesh & collision triangle soup
│   ├── models/
│   │   ├── character.glb                  # Player character model (auto-normalized to 1.80m standing height)
│   │   ├── desert-eagle.glb               # Desert Eagle first-person weapon model
│   │   └── korth.glb                      # Revolver weapon model
│   └── ui/
│       ├── perf_metrics.rml / .rcss       # Tactical telemetry HUD overlay
│       ├── console.rml / .rcss            # Quake-style developer console overlay
│       ├── menu_shell.rml / .rcss         # Main tabbed settings & debug menu shell
│       ├── menu_debug.rml                 # Debug tab (visualizers, network lag/loss sliders)
│       └── hud.rml / .rcss                # Tactical in-game crosshair & weapon status HUD
├── shaders/
│   ├── vs_mesh.sc / fs_mesh.sc            # bgfx forward geometry shaders
│   ├── vs_lines.sc / fs_lines.sc          # bgfx 3D debug line visualizer shaders
│   ├── vs_rmlui.sc / fs_rmlui.sc          # bgfx 2D RmlUi orthographic shaders
│   └── varying.def.sc                     # bgfx shader interface definition
├── src/
│   ├── client/
│   │   ├── main.cpp                       # Client entry point
│   │   ├── ClientApp.cpp / .hpp           # SDL3 loop, window events, audio loading, sound switcher, freecam
│   │   ├── ClientConsoleOverlay.cpp / .hpp# RmlUi developer console with log mirror & command history
│   │   ├── InputManager.cpp / .hpp        # SDL3 mouse and keyboard polling
│   │   ├── MenuSystem.cpp / .hpp          # Multi-tab settings menu with CVar synchronization
│   │   ├── NetworkClient.cpp / .hpp       # GNS connection handling, global fake ping/loss, lead telemetry
│   │   ├── PerformanceMetrics.cpp / .hpp  # Rolling frame metrics (FPS, 1% Lows, CPU/GPU, pure UDP RTT)
│   │   ├── PredictionEngine.cpp / .hpp    # Local client movement prediction & zero-overhead server reconciliation
│   │   ├── RemoteEntityBuffer.cpp / .hpp  # Remote player interpolation buffer & time synchronizer
│   │   ├── WeaponFeedback.cpp / .hpp      # Client weapon feedback, recoil recovery, dynamic gunshot sound dispatch
│   │   ├── audio/
│   │   │   ├── AudioSystem.cpp / .hpp     # Dedicated Core 2 miniaudio engine, voice pool & mixer
│   │   │   └── AudioTypes.hpp             # Lock-free SPSC AudioCommand queue & sound definitions (22LR, 556, 762)
│   │   ├── ui/
│   │   │   ├── TelemetryHUD.cpp / .hpp    # RmlUi DataModel "metrics" binding & 10 Hz throttle
│   │   │   └── HudOverlay.cpp / .hpp      # In-game weapon HUD and hit marker system
│   │   └── renderer/
│   │       ├── BgfxRenderer.cpp / .hpp    # bgfx rendering engine (MSAA, aniso, viewmodel pass, debug lines)
│   │       └── RmlUiBgfxRenderer.cpp/.hpp # bgfx 2D render interface for RmlUi
│   ├── core/
│   │   ├── JobSystem.cpp / .hpp           # Lock-free Chase-Lev work-stealing worker pool (Core 3..N)
│   │   ├── ConsoleVariables.cpp / .hpp    # Lock-free atomic CVar registry, FNV-1a hashing & command dispatcher
│   │   ├── CrashHandler.cpp / .hpp        # Windows SEH minidump handler (crash_dump.dmp)
│   │   ├── RingBuffer.hpp                 # Lock-free telemetry ring buffer
│   │   ├── GltfLoader.cpp / .hpp          # Binary glTF 2.0 (.glb) parser with direct Jolt collision triangle soup
│   │   ├── StateVerification.hpp          # 64-bit FNV-1a state hasher & net_dumptick desync diff logger
│   │   └── Logger.cpp / .hpp              # Zero-alloc short-circuiting multi-sink logger
│   ├── server/
│   │   ├── ServerMain.cpp                 # Dedicated server listener, 128 Hz tick loop, bot execution
│   │   ├── ServerConsoleInput.cpp / .hpp  # Non-blocking background stdin reader and main-thread command drain
│   │   ├── HitscanResolver.cpp / .hpp     # Server-side authoritative hitscan raycast & damage application
│   │   ├── BotController.cpp / .hpp       # Autonomous bot simulation and pathing
│   │   └── LagCompensator.cpp / .hpp      # Server-side historical entity rollback for lag-compensated hit registration
│   └── simulation/
│       ├── SimulationThread.cpp / .hpp    # Dedicated Core 1 128Hz worker thread & double-buffered snapshots
│       ├── CollisionWorld.cpp / .hpp      # Jolt physics system, static mesh collider, capsule sweeping
│       ├── PlayerController.cpp / .hpp    # Kinematic character controller, tactical movement math
│       ├── WeaponSystem.cpp / .hpp        # Hitscan weapons, spread, recoil recovery, ammo management
│       └── SimulationTypes.hpp            # Vector math, bounding volumes, and packed snapshot structs
└── bin/
    ├── client.exe                         # Client executable
    ├── server.exe                         # Dedicated server executable
    └── assets/                            # Runtime fonts, UI templates, audio files, models, and maps
```

---

## 6. Core Architectural Rules & Engineering Guidelines

### 6.1 Build & Autonomous Execution Policy
- Never execute build commands (`cmake --build`, compiler invocations, or process launches) autonomously.
- Always prepare, validate, and document code modifications first, and provide the exact commands for the developer to run in their terminal.

### 6.2 128 Hz Simulation & Hot-Path Invariants
- **Strict Fixed-Timestep Non-Blocking Rule**:
  - The authoritative simulation tick runs at 128 Hz ($7.8125\text{ ms}$ per tick).
  - Never execute blocking operations (file I/O, synchronous socket waits, `std::cin` / `getline`, kernel thread sleeps) on the main simulation or render thread.
  - Server stdin console input runs on a dedicated worker thread (`ServerConsoleInput`), batching completed lines into a mutex-guarded queue drained once per tick via `std::swap`.
- **Lock-Free Hot-Path CVar Reads**:
  - CVar lookups and value queries inside simulation steps, movement integration, or rendering loops must be lock-free.
  - Always use atomic primitive loads (`m_valBool.load(std::memory_order_relaxed)`) or atomic index acquisition for double-buffered strings (`m_activeStringIdx.load(std::memory_order_acquire)`).

### 6.3 Zero-Allocation & Memory Management Rules
- **Zero Runtime Heap Allocation on Render/Tick Loops**:
  - Allocations via `malloc`, `free`, `new`, `delete`, `std::vector::push_back` (causing reallocations), or dynamic `std::string` allocations are strictly forbidden inside frame loops (`Render`, `ProcessInput`, `UpdateSimulation`).
  - Use pre-allocated structures (`RingBuffer.hpp`, stack bitwriters, fixed-size command histories).

### 6.4 bgfx Renderer & Shaders Architecture
- **Model Height Normalization**:
  - `character.glb` is exported in centimeters/unscaled units. `ClientApp` dynamically calculates `m_characterScale = 1.80m / rawHeight` upon loading and scales orientation axes in the world matrix to ensure characters match standard player capsule hulls.
- **Dedicated ViewModel Pass**:
  - Weapon models are rendered with a dedicated view-space projection (60° FOV, near 0.02, far 10.0) with procedural sway, bob, and recoil kick.
- **Immediate Debug Lines**:
  - 3D debug lines are pushed via `BgfxRenderer::PushLine()` during the frame and automatically rendered in a single pass without persistent heap allocations.

### 6.5 MinGW-w64 Windows x64 ABI & AVX Alignment Rules
- **Stack Misalignment Workaround (GCC PR target/54412)**:
  - GCC on 64-bit Windows cannot reliably guarantee 32-byte stack alignment across function boundaries under the 16-byte Windows x64 ABI.
  - Enabling `-mavx` or `-mavx2` causes GCC to emit 256-bit `vmovdqa` instructions inside C++20 `std::format` union copies, leading to deterministic `0xC0000005` access violation crashes.
  - Jolt Physics and engine code must be compiled with SSE4.2 on MinGW Windows (`USE_AVX2=OFF`, `USE_AVX=OFF`, `USE_SSE4_2=ON`, `USE_SSE4_1=ON`) with `-mstackrealign`.

### 6.6 RmlUi Integration & Thread Safety Rules
- **Single Context Invariant**:
  - All UI elements (HUD, console, modal menus) share the single `"main"` `Rml::Context`.
- **Reactive Model Synchronization**:
  - Never poll/overwrite RmlUi data models every frame inside `Update()` during active user drag events. CVars are synchronized only on tab switch/open (`SetTab` / `Show`), while user slider inputs dispatch reactively via `sync_debug` event bindings to prevent slider fighting.

### 6.7 Logging, Diagnostics & Error Handling Guidelines
- **Zero-Alloc Logging Macros**:
  - Always use `LOG_TRACE`, `LOG_DEBUG`, `LOG_INFO`, `LOG_WARN`, `LOG_ERROR`, and `LOG_FATAL`.
- **Guarded State Verification**:
  - State hash verification tables and multi-line console dumps must be guarded behind `core::net_dumptick.GetBool()` to prevent terminal I/O stalls and frame drops during packet loss reconciliation.

### 6.8 SDL3 Input & Modal Capture Guidelines
- When modal menus or developer console are active, all window events pass through `ProcessEvent` first, suppressing gameplay actions while preserving clean relative mouse state.

### 6.9 Compiler Warning Standards (-Werror Policy)
- The project compiles with `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror`. All code in `src/` must compile with zero warnings under GCC 14+ / Clang.

### 6.10 4-Tier Multithreading & Core Affinity Rules
- **Core 0**: Main & Render Thread (`SDL_PollEvent`, bgfx render loop, RmlUi HUD).
- **Core 1**: 128Hz Deterministic Simulation Worker (`SimulationThread`).
- **Core 2**: miniaudio Real-time Audio Device Mixer (`AudioSystem`).
- **Core 3..N**: Job System Worker Pool (`JobSystem`, parallel glTF loading, physics queries).

### 6.11 Real-Time Audio Callback Constraints
- Audio callback runs at `THREAD_PRIORITY_TIME_CRITICAL`. Zero heap allocations, zero blocking I/O, and zero mutex locks.
- First-person weapon fire uses direct 2D stereo bypass (`PlaySound2D`) to eliminate spatial lag while moving.
- Dynamic sound variation switching (`Gunshot556`, `Gunshot762x39`, `Gunshot762x54r`, `Gunshot22LR`) routes instantly through `WeaponFeedback`.

### 6.12 Client-Side Prediction, Server Reconciliation & Network Simulation
- **Global Network Emulation**:
  - `net_fakeping` (0–1000 ms) and `net_fakeloss` (0–100%) use global socket configuration (`SteamNetworkingUtils()->SetGlobalConfigValueInt32/Float`).
  - Simulated latency is split symmetrically (`FakePacketLag_Send = fakePing / 2`, `FakePacketLag_Recv = fakePing / 2`) on the client side, producing an exact round-trip ping without server-side double multipliers.
- **Measured Latency Telemetry**:
  - Telemetry HUD queries pure socket ping from GNS (`status.m_nPing`) and measures command-acknowledgment lead ticks (`m_lastSentSeq - m_lastAckSeq`).
- **Zero-Drift Rollback Reconciliation**:
  - Client predicts 128 Hz ticks into a 256-slot ring buffer. When server snapshots arrive, drift $> 0.01\text{ units}$ initiates deterministic re-simulation of pending commands.

### 6.13 Weapon Feedback, Bullet Tracers & Impact Visualizers
- **Bullet Tracers (`r_drawbullettracer`)**:
  - High-visibility muzzle-to-impact beam tracers enqueued into fixed-capacity ring buffers on weapon discharge.
  - Rendered with 80ms beam persistence and sub-millisecond per-frame lifetime decay without heap allocations.
- **Bullet Surface Impacts (`r_drawbulletimpact`)**:
  - Authoritative hitscan raycast computes exact contact point and surface normal on Jolt static geometry.
  - Renders a 3D orthogonal coordinate cross with surface normal needle for 4.0 seconds, dynamically controllable in the ESC Debug Menu and developer console.
- **Air Acceleration & Crouch-Jump Kinetics**:
  - Authentic Counter-Strike / Source style air acceleration wish speed cap ($v_{\text{wish}} = 0.76\text{ m/s}$ / $30\text{ ups}$).
  - Full running horizontal momentum ($5.80\text{ m/s}$) is preserved during mid-air duck transitions (crouch-jumping), while grounded speed is strictly capped to stance limits ($1.95\text{ m/s}$ crouch, $3.10\text{ m/s}$ walk, $5.80\text{ m/s}$ run).
