# Tactical Shooter - Complete & Exhaustive Project Handover

**Project Directory**: `C:\Users\PC\Desktop\TacticalShooterGame`  
**Target Specifications**: 128 Hz Competitive Tactical FPS Engine  
**Core Technologies**: C++20, Vulkan 1.3, JoltPhysics, Valve GameNetworkingSockets (GNS), SDL3, MinGW-w64 (GCC 14+), CMake 4.4+, Ninja.

---

## Table of Contents
1. [Project Overview & Core Systems](#1-project-overview--core-systems)
3. [Shader Pipeline Setup & SPIR-V Generation](#3-shader-pipeline-setup--spir-v-generation)
4. [Step-by-Step Guide to Build and Run the Game](#4-step-by-step-guide-to-build-and-run-the-game)
5. [Directory Layout & File Reference](#5-directory-layout--file-reference)
6. [Core Architectural Rules & Engineering Guidelines](#6-core-architectural-rules--engineering-guidelines)
   - [6.1 Build & Autonomous Execution Policy](#61-build--autonomous-execution-policy)
   - [6.2 128 Hz Simulation & Hot-Path Invariants](#62-128-hz-simulation--hot-path-invariants)
   - [6.3 Zero-Allocation & Memory Management Rules](#63-zero-allocation--memory-management-rules)
   - [6.4 Vulkan 1.3 & GPU Resource Lifetime Guidelines](#64-vulkan-13--gpu-resource-lifetime-guidelines)
   - [6.5 MinGW-w64 Windows x64 ABI & AVX Alignment Rules](#65-mingw-w64-windows-x64-abi--avx-alignment-rules)
   - [6.6 RmlUi Integration & Thread Safety Rules](#66-rmlui-integration--thread-safety-rules)
   - [6.7 Logging, Diagnostics & Error Handling Guidelines](#67-logging-diagnostics--error-handling-guidelines)
   - [6.8 SDL3 Input & Modal Capture Guidelines](#68-sdl3-input--modal-capture-guidelines)
   - [6.9 Compiler Warning Standards (-Werror Policy)](#69-compiler-warning-standards--werror-policy)

---

## 1. Project Overview & Core Systems

### 1.1 Architecture
- **128 Hz Simulation Loop**: Fixed-rate discrete tick rate for high-fidelity competitive projectile physics and movement prediction.
- **Clustered Forward+ Renderer**: 
  - Splits view frustum into a 3D grid ($120 \times 68 \times 24$ = 195,840 clusters).
  - Compute shader computes bounding boxes in camera view space (`cluster_build.comp`).
  - Compute shader culls point lights and creates a per-cluster light index list (`cluster_cull.comp`).
  - Double-buffered forward render pass with 4x MSAA resolving directly into swapchain images (`forward_opaque.vert`, `forward_opaque.frag`).
- **Physics**: Multi-threaded rigid body and kinematic controller queries powered by JoltPhysics.
- **Networking**: Client-server architecture built on Valve's GameNetworkingSockets with UDP protocol, packet sequence numbering, and ping tracking.
- **Windowing/Input**: SDL3 providing raw relative mouse input motion.
- **High-Performance Lock-Free CVar Architecture**: Zero-mutex, zero-allocation reads on 128 Hz hot paths with atomic storage, double-buffered string storage, and case-insensitive FNV-1a hashing.
- **Dedicated Non-Blocking Server Stdin Reader**: Dedicated worker thread reading `std::cin` without blocking or hitching the authoritative 128 Hz simulation tick loop.
- **In-Game Developer Console Overlay**: Drop-down Quake-style developer terminal (`~` / `F2`) backed by RmlUi with live log mirroring, 64-command history, and auto-scrolling.
- **Immediate-Mode 3D Debug Visualizer**: Double-buffered 64 KB host-visible ring buffers rendering player OBB hitboxes, Jolt physics colliders, swept kinematic capsules, and persistent 2.0s hitscan bullet tracers.
- **First-Person Viewmodel Rendering**: Dedicated forward pipeline rendering weapon meshes with procedural viewmodel sway, walking bobbing, and recoil inertia.
---
## 2. Project Objectives & Core Engineering Goals

The mission of this project is to build a tournament-grade, competitive tactical first-person shooter engine from scratch in modern C++20, matching the mechanical precision of Counter-Strike 2 and Valorant without third-party engine bloat.

### 2.1 Competitive Gameplay Goals
- **High-Lethality Tactical Combat:** Precise first-shot accuracy, strict headshot multipliers, and punishing recoil curves that prioritize crosshair placement, tactical positioning, and disciplined burst-fire over run-and-gun spraying.
- **Counter-Strafing & Movement Discipline:** Kinematic movement governed by real-world SI metric units ($v_{\text{max}} = 6.5\text{ m/s}$). Movement speed directly degrades weapon accuracy, enforcing instant stops via counter-strafing to re-enter the pinpoint deadzone threshold ($< 2.15\text{ m/s}$).
- **Two-Tier Gunplay Separation:**
  - *System A (Deterministic Recoil):* Learnable, pattern-driven climb and sway that drives visible camera aim-punch and viewmodel kick.
  - *System B (Dynamic Inaccuracy):* Velocity-scaled spread cones generating uniform 2D disc dispersion ($r = R\sqrt{\xi}$), decoupled from camera orientation.
- **Fair Hitscan Validation:** Parallax-corrected bullet paths from weapon muzzle to true impact points, backed by server-side lag compensation and historical hitbox rewinding to eliminate latency advantages.

### 2.2 Core Technical & Performance Goals
- **Strict 128 Hz Deterministic Simulation:** Maintain an uncompromising $7.8125\text{ ms}$ fixed tick on both client and dedicated server. Given identical inputs and initial state, simulation steps must produce identical state bit-for-bit with verified checksum hashes.
- **Zero-Allocation Hot Paths:** Eliminate all runtime heap allocations (`malloc`, `new`, dynamic container resizing) inside tick simulation, rendering loops, and netcode dispatch. Memory must remain cacheline-hot using static buffers, arenas, and pre-allocated ring buffers.
- **Low-Latency Rollback Netcode:** Server-authoritative architecture built on Valve's GameNetworkingSockets. The client optimistically predicts local actions, cleanly reconciles against authoritative snapshots, and resimulates mispredicted ticks while suppressing non-deterministic side effects.
- **Asynchronous, Multi-Threaded Engine Layout:**
  - Decouple the fixed 128 Hz simulation tick from high-refresh-rate rendering ($144\text{--}360+\text{ FPS}$) via snapshot interpolation ($\alpha$-blending).
  - Distribute culling, asset decompression, and secondary Vulkan command buffer recording across a dedicated worker pool.
- **Autonomous Headless Server Operation:** Guarantee that the dedicated server builds into a lightweight, headless binary running without windowing, SDL, or Vulkan dependencies on Linux/Windows VPS infrastructure, controlled cleanly via non-blocking stdin and CVars.
- **Unified CVar & UI State of Truth:** Establish a lock-free Console Variable registry as the persistent single source of truth, surfaced dynamically through an in-game RmlUi HUD and ESC settings menu.
---
## 3. Shader Pipeline Setup & SPIR-V Generation

### 3.1 Verify `shaders/forward_opaque.frag`
Ensure Set 1 bindings in `shaders/forward_opaque.frag` are:
```glsl
layout(std430, set = 1, binding = 1) readonly buffer LightBuffer {
    PointLight lights[];
};

layout(std430, set = 1, binding = 2) readonly buffer LightGridBuffer {
    LightGrid lightGrid[];
};

layout(std430, set = 1, binding = 3) readonly buffer GlobalLightIndexList {
    uint globalLightIndexList[];
};
```
And inside `main()`:
```glsl
uint lightCount = min(gridEntry.count, 64u);
for (uint i = 0u; i < lightCount; ++i) {
    uint lightIndex = globalLightIndexList[gridEntry.offset + i];
    // evaluate point light PBR
}
```

### 3.3 Verify RmlUi HUD Shaders (`shaders/rmlui.vert` & `shaders/rmlui.frag`)
RmlUi renders 2D geometry using specialized vertex and fragment shaders:
- **`shaders/rmlui.vert`**: Takes position `vec2`, color `vec4` (unorm), and texture coordinates `vec2`. Transforms vertices with a $4 \times 4$ orthographic projection push constant.
- **`shaders/rmlui.frag`**: Samples bound texture (`set = 0, binding = 0`) multiplied by interpolated vertex color.

Compile RmlUi shaders:
```powershell
glslc shaders/rmlui.vert -o shaders/rmlui.vert.spv
glslc shaders/rmlui.frag -o shaders/rmlui.frag.spv
```

### 3.4 Verify Debug Line Shaders (`shaders/debug_line.vert` & `shaders/debug_line.frag`)
Immediate-mode 3D debug line visualizer:
- **`shaders/debug_line.vert`**: Takes `vec3` position and packed `uint` RGBA8 color; transforms vertices with a 64-byte `mat4` ViewProjection push constant. Unpacks color to `vec4` linear output.
- **`shaders/debug_line.frag`**: Passes through interpolated vertex color with alpha blending.

Compile Debug Line shaders:
```powershell
glslc shaders/debug_line.vert -o shaders/debug_line.vert.spv
glslc shaders/debug_line.frag -o shaders/debug_line.frag.spv
```

---

## 4. Step-by-Step Guide to Build and Run the Game

Open PowerShell in `C:\Users\PC\Desktop\TacticalShooterGame`:

### Step 1: Compile All Shaders (Forward+, RmlUi & Debug Lines)
```powershell
glslc shaders/forward_opaque.vert -o shaders/forward_opaque.vert.spv
glslc shaders/forward_opaque.frag -o shaders/forward_opaque.frag.spv
glslc shaders/cluster_build.comp -o shaders/cluster_build.comp.spv
glslc shaders/cluster_cull.comp -o shaders/cluster_cull.comp.spv
glslc shaders/rmlui.vert -o shaders/rmlui.vert.spv
glslc shaders/rmlui.frag -o shaders/rmlui.frag.spv
glslc shaders/debug_line.vert -o shaders/debug_line.vert.spv
glslc shaders/debug_line.frag -o shaders/debug_line.frag.spv
```

### Step 2: Compile the Project (Ninja Preset)
```powershell
cmake --build --preset ninja-debug
```
*Or directly targeting client or server:*
```powershell
cmake --build build-debug --target client
cmake --build build-debug --target server
```

*(Assets from `assets/` and shaders from `shaders/` are automatically copied to the build output directory `build-debug/bin/` by CMake post-build commands).*

### Step 3: Run Server First, Then Client
**Terminal 1 (Dedicated Server):**
```powershell
cd C:\Users\PC\Desktop\TacticalShooterGame\build-debug\bin
.\server.exe
```
*Live Headless Server Commands (Non-blocking Stdin Console):*
- **`help`** or **`cvarlist`**: List all registered CVars and console commands.
- **`find <pattern>`**: Search for CVars or commands matching a substring.
- **`status`**: Print server tick rate, connected client counts, and network statistics.
- **`sv_cheats [0|1]`**: Enable or disable cheat-protected commands and CVars.
- **`<cvar_name> <value>`**: Set any CVar dynamically at runtime (e.g. `cl_predict 1`, `net_fakelag 20`).
- **`quit`** or **`exit`**: Gracefully shutdown the server and unblock background threads.

**Terminal 2 (Client):**
```powershell
cd C:\Users\PC\Desktop\TacticalShooterGame\build-debug\bin
.\client.exe
```

*In-game controls & shortcuts:*
- **Middle Mouse Button**, **`C`** (when closed), or **`~`** (Tilde / Grave / `` ` ``): Toggle In-Game Developer Console Overlay (RmlUi HUD).
  - When opened: Mouse cursor is uncaptured and visible; type commands (`r_drawhitboxes 1`, `r_drawcollision 1`, `sensitivity 0.025`).
  - Closing console: Click **Middle Mouse Button**, press **`ESC`**, or press **`~`**.
  - Use **`Up`** / **`Down`** arrows to browse through the 64-command history.
- **`V`** (or **`F4`**): Toggle between **6-DOF Freecam (Noclip)** and **Kinematic Walk (Physics)**.
  - In Freecam: `W`/`S` (Fly forward/backward along crosshair pitch/yaw), `A`/`D` (strafe), `Space` (ascend), `Ctrl`/`C` (descend).
  - `Left Shift`: Sprint boost (3.5x speed).
  - `Left Alt`: Precision slow crawl (0.25x speed).
  - `Mouse Wheel`: Dynamically adjust freecam flight speed (50 to 50,000 u/s).
- **`H`** (or **`F5`**): Instantly teleport back to map center elevation.
- **`F3`** (or **`F1`**): Toggle frame limiter between **240 FPS** and **UNLIMITED**.
- **`ESC`**: Clean graceful shutdown (writes minidump if an unexpected crash occurs).

---

## 5. Directory Layout & File Reference

```
TacticalShooterGame/
├── CMakeLists.txt                         # Root CMake configuration (BCrypt, RMLUI_STATIC_LIB, Ninja)
├── CMakePresets.json                      # Presets including ninja-debug (build-debug/)
├── docs/
│   └── MapFormat.md                       # Comprehensive JSON & binary map specification
├── extern/
│   ├── nlohmann/json.hpp                  # Modern C++ JSON library (v3.11.3, single-header)
│   ├── cgltf/cgltf.h                      # Single-header glTF 2.0 parser
│   └── ...                                # SDL3, Jolt, GNS, RmlUi, Volk, VMA
├── assets/
│   ├── fonts/
│   │   ├── RobotoMono-Regular.ttf         # Monospace font for telemetry HUD & console
│   │   └── RobotoMono-Bold.ttf            # Bold font variant
│   └── ui/
│       ├── perf_metrics.rml               # Tactical telemetry HUD document & data bindings
│       ├── perf_metrics.rcss              # HUD style sheet (tactical dark theme, neon accents)
│       ├── console.rml                    # Quake-style developer console overlay document
│       └── console.rcss                   # Console style sheet (semi-transparent dark theme, log classes)
├── shaders/
│   ├── cluster_build.comp                 # Compute shader: generates view-space cluster AABBs
│   ├── cluster_cull.comp                  # Compute shader: culls lights into cluster grid
│   ├── forward_opaque.vert                # Vertex shader: clustered Forward+ geometry
│   ├── forward_opaque.frag                # Fragment shader: clustered Forward+ PBR evaluation
│   ├── debug_line.vert                    # Vertex shader: immediate-mode 3D debug lines
│   ├── debug_line.frag                    # Fragment shader: debug line colored pass
│   ├── rmlui.vert                         # Vertex shader: 2D orthographic UI projection
│   ├── rmlui.frag                         # Fragment shader: textured/colored UI elements
│   └── *.spv                              # Compiled SPIR-V binaries
├── src/
│   ├── client/
│   │   ├── main.cpp                       # Client entry point
│   │   ├── ClientApp.cpp / .hpp           # SDL3 loop, window events, 240 FPS limiter, console & freecam routing
│   │   ├── ClientConsoleOverlay.cpp / .hpp# RmlUi developer console overlay with log mirror & command history
│   │   ├── InputManager.cpp / .hpp        # SDL3 mouse and keyboard polling
│   │   ├── NetworkClient.cpp / .hpp       # GNS connection handling, packet transmission
│   │   ├── PerformanceMetrics.cpp / .hpp  # Rolling frame metrics (FPS, 1% Lows, CPU/GPU, RTT)
│   │   ├── PredictionEngine.cpp / .hpp    # Local client movement prediction and server reconciliation
│   │   ├── RemoteEntityBuffer.cpp / .hpp  # Remote player interpolation and jitter buffer
│   │   ├── WeaponFeedback.cpp / .hpp      # Client weapon feedback, camera punch, bullet impact decals
│   │   ├── audio/
│   │   │   ├── AudioSystem.cpp / .hpp     # Dedicated Core 2 miniaudio engine, voice pool & mixer
│   │   │   └── AudioTypes.hpp             # Lock-free SPSC AudioCommand queue & sound definitions
│   │   ├── ui/
│   │   │   └── TelemetryHUD.cpp / .hpp    # RmlUi DataModel "metrics" binding & 10 Hz throttle
│   │   └── renderer/
│   │       ├── VulkanContext.cpp / .hpp   # Vulkan 1.3 instance, devices, Immediate mode swapchain
│   │       ├── ForwardRenderer.cpp / .hpp # 4x MSAA render pass, double-buffered command recording
│   │       ├── SecondaryCommandBuffers.cpp/.hpp # Per-worker VkCommandPool & parallel secondary buffer recording
│   │       ├── ClusteredLighting.cpp /.hpp# Descriptor layouts, compute dispatch, cluster buffers
│   │       ├── GpuProfiler.cpp / .hpp     # Double-buffered Vulkan timestamp query pool (64 slots)
│   │       ├── DebugLinePass.cpp / .hpp   # Immediate-mode 3D line drawing pass (OBBs, colliders, hitscans)
│   │       ├── ViewModelRenderer.cpp /.hpp# Dedicated 4x MSAA viewmodel pass with procedural sway/bobbing
│   │       ├── VulkanTextureUpload.cpp/.hpp# Host-visible VMA staging and optimal texture layout transitions
│   │       ├── MeshBuffer.cpp / .hpp      # GPU device-local vertex & index buffer manager
│   │       ├── RenderPassForward.cpp /.hpp# Forward+ MSAA render pass encapsulation
│   │       ├── RmlUiRenderInterface.cpp/.hpp # Vulkan 1.3 2D rendering backend for RmlUi
│   │       └── VulkanDebug.cpp / .hpp     # Validation layers and GPU crash breadcrumbs
│   ├── core/
│   │   ├── JobSystem.cpp / .hpp           # Lock-free Chase-Lev work-stealing worker pool (Core 3..N)
│   │   ├── ConsoleVariables.cpp / .hpp    # Lock-free atomic CVar registry, FNV-1a hashing & command dispatcher
│   │   ├── CrashHandler.cpp / .hpp        # Windows SEH minidump handler (crash_dump.dmp)
│   │   ├── RingBuffer.hpp                 # Lock-free telemetry ring buffer
│   │   ├── ArenaAllocator.hpp             # High-speed linear allocator
│   │   ├── ResourceHandle.hpp             # Lightweight opaque generational handle definition
│   │   ├── ResourceManager.cpp / .hpp     # Non-blocking async texture/mesh loader with deferred destruction
│   │   ├── EntityRegistry.cpp / .hpp      # 1024-slot fixed pool ECS for non-player world objects
│   │   ├── Logger.cpp / .hpp              # Zero-alloc short-circuiting multi-sink logger
│   │   ├── GltfImporter.cpp / .hpp        # Binary glTF 2.0 (.glb) parser using single-header cgltf
│   │   └── MapLoader.cpp / .hpp           # Unified client/server map manifest and static geometry loader
│   ├── server/
│   │   ├── ServerMain.cpp                 # Dedicated server listener, 128 Hz tick loop
│   │   ├── ServerConsoleInput.cpp / .hpp  # Non-blocking background stdin reader and main-thread command drain
│   │   ├── HitscanResolver.cpp / .hpp     # Server-side authoritative hitscan raycast & damage application
│   │   ├── BotController.cpp / .hpp       # Autonomous bot simulation and pathing
│   │   └── LagCompensator.cpp / .hpp      # Server-side historical entity rollback for lag-compensated hit registration
│   └── simulation/
│       ├── SimulationThread.cpp / .hpp    # Dedicated Core 1 128Hz worker thread & double-buffered snapshots
│       ├── CollisionWorld.cpp / .hpp      # Jolt physics system, shape casting, ray casting
│       ├── PlayerController.cpp / .hpp    # Kinematic character controller, GoldSrc/Source-style movement
│       ├── WeaponSystem.cpp / .hpp        # Hitscan weapons, spread, recoil, and ammo management
│       ├── SimulationTypes.hpp            # Vector math, bounding volumes, and packed snapshot structs
│       └── MovementConfig.hpp             # Physics tickrate constants, player acceleration/speed
└── build-debug/
    └── bin/
        ├── client.exe                     # Client executable
        ├── server.exe                     # Dedicated server executable
        ├── assets/                        # Copied runtime fonts, UI templates, audio files, and maps
        └── shaders/                       # Directory containing all .spv binaries for runtime
```

---

## 6. Core Architectural Rules & Engineering Guidelines

This section defines the mandatory architectural rules, performance invariants, and development guidelines that must be adhered to by all developers and AI agents working in this repository.

### 6.1 Build & Autonomous Execution Policy
- **Autonomous Terminal Command Prohibition**:
  - Never execute build commands (`cmake --build`, compiler invocations, or process launches) autonomously.
  - Always prepare, validate, and document code modifications first, and provide the exact commands for the developer to run in their terminal.

### 6.2 128 Hz Simulation & Hot-Path Invariants
- **Strict Fixed-Timestep Non-Blocking Rule**:
  - The authoritative simulation tick runs at 128 Hz ($7.8125\text{ ms}$ per tick).
  - Never execute blocking operations (file I/O, synchronous socket waits, `std::cin` / `getline`, kernel thread sleeps) on the main simulation or render thread.
  - Server stdin console input MUST run on a dedicated worker thread (`ServerConsoleInput`), batching completed lines into a mutex-guarded queue drained once per tick via `std::swap`.
- **Lock-Free Hot-Path CVar Reads**:
  - CVar lookups and value queries inside simulation steps, movement integration, or rendering loops must be lock-free.
  - Always use atomic primitive loads (`m_valBool.load(std::memory_order_relaxed)`) or atomic index acquisition for double-buffered strings (`m_activeStringIdx.load(std::memory_order_acquire)`).
  - Never introduce `std::mutex` acquisitions, hash table rehashes, or heap string copying into hot per-tick or per-frame paths.

### 6.3 Zero-Allocation & Memory Management Rules
- **Zero Runtime Heap Allocation on Render/Tick Loops**:
  - Allocations via `malloc`, `free`, `new`, `delete`, `std::vector::push_back` (causing reallocations), or dynamic `std::string` allocations are strictly forbidden inside frame loops (`RenderFrame`, `ProcessInput`, `UpdatePhysics`).
  - Use pre-allocated structures:
    - **Host-Visible Vertex Ring Buffers**: e.g. `DebugLinePass::BUFFER_SIZE_BYTES` (64 KB fixed buffer per frame in flight).
    - **Fixed Capacity Ring Buffers**: `RingBuffer.hpp`, `ClientConsoleOverlay::PENDING_CAP` (512 lines), `HISTORY_CAP` (64 commands).
    - **Linear Arena Allocators**: `ArenaAllocator.hpp` for transient frame-scoped data.
    - **Generational Entity Pools**: `EntityRegistry` with fixed capacity pools (1024 slots).
- **Asynchronous Staging for Asset Ingestion**:
  - Heavy asset decoding (glTF parsing, PNG/JPEG decompression via `stb_image`) must occur asynchronously on worker threads in `ResourceManager`.
  - Main thread only handles device-local GPU uploads and descriptor bindings.

### 6.4 Vulkan 1.3 & GPU Resource Lifetime Guidelines
- **Double-Buffering & Synchronization**:
  - All per-frame resources (command buffers, descriptor buffers, camera UBOs, timestamp query slots) must be double-buffered (`MAX_FRAMES_IN_FLIGHT = 2`).
  - Never mutate a buffer, image, or descriptor set currently in flight on the GPU. Wait on the appropriate `VkFence` before recording commands for that frame slot.
- **Resource Destruction Protocol**:
  - Always call `vkDeviceWaitIdle(m_vulkanContext.GetDevice())` before releasing Vulkan pipelines, render passes, framebuffers, textures, or allocators during application shutdown or resize.
- **Descriptor Set Layout Hierarchy**:
  - **Set 0**: Frame-global data (Camera UBO: `viewProj`, `view`, `camPos`).
  - **Set 1**: Lighting & Scene storage buffers (Cluster AABBs, Light buffer, Light grid, Global light indices).
  - **Set 2**: Material bindings (`uAlbedoMap` combined image sampler).
  - **Fallback Rule**: If a mesh primitive does not possess a diffuse texture, always bind the persistent 1x1 default white texture descriptor set to prevent uninitialized descriptor crashes or SPIR-V sampling faults.
- **MSAA Consistency**:
  - All geometry subpasses in the forward pipeline must match the swapchain multisample configuration (`VK_SAMPLE_COUNT_4_BIT`).

### 6.5 MinGW-w64 Windows x64 ABI & AVX Alignment Rules
- **Stack Misalignment Workaround (GCC PR target/54412)**:
  - GCC on 64-bit Windows cannot reliably guarantee 32-byte stack alignment across function boundaries under the 16-byte Windows x64 ABI.
  - Enabling `-mavx` or `-mavx2` causes GCC to emit 256-bit `vmovdqa` instructions inside C++20 `std::format` / `std::basic_format_arg` union copies, leading to deterministic `0xC0000005` access violation crashes.
  - **Rule**: Jolt Physics and engine code must be compiled with SSE4.2 on MinGW Windows (`USE_AVX2=OFF`, `USE_AVX=OFF`, `USE_SSE4_2=ON`, `USE_SSE4_1=ON`).
  - Maintain `-mstackrealign` in project optimization flags.

### 6.6 RmlUi Integration & Thread Safety Rules
- **Single Context Invariant**:
  - Never initialize multiple `Rml::Context` instances. The entire UI (tactical telemetry HUD, developer console overlay, modal menus) must share the single `"main"` context created in `ClientApp`.
- **Main-Thread DOM Access Rule**:
  - RmlUi's DOM is not thread-safe. Never query, modify, append, or remove elements from worker threads or logging callbacks.
  - External log messages or network notifications must be pushed to a thread-safe staging buffer (mutex-guarded array or lock-free ring buffer) and drained onto the DOM exclusively on the main thread during frame updates.
- **Static Library Compilation**:
  - Always define `RMLUI_STATIC_LIB` across all client compilation units to ensure consistent MSVC/MinGW linking without DLL import/export symbol mangling.

### 6.7 Logging, Diagnostics & Error Handling Guidelines
- **Zero-Alloc Logging Macros**:
  - Always use `LOG_TRACE`, `LOG_DEBUG`, `LOG_INFO`, `LOG_WARN`, `LOG_ERROR`, and `LOG_FATAL`.
  - Never invoke raw `std::cout` or `printf` on performance-critical paths.
- **LogCategory Enum Integrity**:
  - Always use `core::LogCategory::Render` (abbreviated `[RNDR]`). Never use the non-existent identifier `core::LogCategory::Renderer`.
  - Available categories: `General`, `Net`, `Physics`, `Render`, `Resource`, `Sim`, `Entity`, `Console`.
- **Third-Party Diagnostics Routing**:
  - Jolt trace callbacks (`JPH::Trace`) and RmlUi log interfaces must be redirected to `core::Logger`.
  - Never call `JPH_ASSERT(false)` or `abort()` inside diagnostic callbacks for routine informational warnings (such as overlapping triangle splits in `AABBTreeBuilder`).

### 6.8 SDL3 Input & Modal Capture Guidelines
- **Modal Input Isolation**:
  - When modal overlays (e.g. `ClientConsoleOverlay`) are active, all window events must pass through `ProcessEvent` first.
  - When the overlay consumes an event, gameplay inputs (WASD movement, weapon firing, jumping) must be suppressed.
  - Relative mouse deltas must still be polled (`SDL_GetRelativeMouseState`) and consumed internally to prevent massive accumulated mouse snaps/jerks when the console is closed.
- **SDL3 API Compatibility**:
  - Remember that `SDL_LockMutex` returns `void` in SDL3 (unlike SDL2 which returned `int`). Call it directly without zero or error code checks.

### 6.9 Compiler Warning Standards (-Werror Policy)
- **Zero Warnings as Errors**:
  - The project compiles with `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror`.
  - All application code in `src/` must compile with zero warnings under GCC 14+ / Clang.
  - External libraries (`extern/`) must always be marked as `SYSTEM` includes in `CMakeLists.txt` to prevent third-party code warnings from failing the build.
  - If third-party inline templates produce warnings in application headers, scope `#pragma GCC diagnostic push/pop` locally rather than disabling warnings globally.

### 6.10 4-Tier Multithreading & Core Affinity Rules
- **Fixed OS Core Layout**:
  - **Core 0**: Main & Render Thread (`SDL_PollEvent`, `vkQueueSubmit`, `vkCmdExecuteCommands`, RmlUi HUD).
  - **Core 1**: 128Hz Deterministic Simulation Worker (`SimulationThread`).
  - **Core 2**: miniaudio Real-time Audio Device Mixer (`AudioSystem`).
  - **Core 3..N**: Job System Worker Pool (`JobSystem`, parallel glTF/texture decoding, secondary Vulkan command buffers).
- **Core 1 Simulation Decoupling**:
  - The simulation thread must NEVER touch Vulkan objects (`VkDevice`, `VkQueue`, `VkCommandPool`, `vkQueueSubmit`) or block on GPU fences.
  - Core 0 never runs simulation steps directly during regular gameplay: it enqueues `UserCommand` structs to Core 1 via lock-free SPSC queues and reads `GetLatestRenderState()` wait-free via double-buffered snapshots.
- **Worker Vulkan Command Pool Isolation**:
  - Each worker thread in `JobSystem` owns a private `VkCommandPool` (`VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT`).
  - Multiple threads must NEVER record draw commands into the same `VkCommandPool` concurrently.

### 6.11 Real-Time Audio Callback Constraints
- **Audio Mix Thread Safety (Core 2)**:
  - The miniaudio mix callback runs at real-time priority (`THREAD_PRIORITY_TIME_CRITICAL`).
  - Zero heap allocations (`malloc`/`new`), zero blocking I/O, and zero `std::mutex` acquisitions in the audio callback.
  - All audio triggers (`PlaySound`, `StopSound`, `SetListener`) must cross thread boundaries exclusively via `SpscCommandQueue<AudioCommand, 512>`.
  - First-person player weapon fire MUST use direct 2D stereo bypass (`AudioFlag_UI` / `PlaySound2D`) to eliminate spatial lag while moving.


