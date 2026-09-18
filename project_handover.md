# Tactical Shooter - Complete & Exhaustive Project Handover

**Project Directory**: `C:\Users\PC\Desktop\TacticalShooterGame`  
**Target Specifications**: 128 Hz Competitive Tactical FPS Engine  
**Core Technologies**: C++20, Vulkan 1.3, JoltPhysics, Valve GameNetworkingSockets (GNS), SDL3, MinGW-w64 (GCC 14+), CMake 4.4+, Ninja.

---

## Table of Contents
1. [Project Overview & Core Systems](#1-project-overview--core-systems)
2. [Complete Log of Historical Problems & Exact Fixes](#2-complete-log-of-historical-problems--exact-fixes)
   - [2.1 Build System & Ninja Migration](#21-build-system--ninja-migration)
   - [2.2 OpenSSL Missing / Crypto Backend (GNS)](#22-openssl-missing--crypto-backend-gns)
   - [2.3 JoltPhysics Include & API Signature Mismatches](#23-joltphysics-include--api-signature-mismatches)
   - [2.4 JoltPhysics & GNS Sign/Conversion Warnings (-Werror)](#24-joltphysics--gns-signconversion-warnings--werror)
   - [2.5 Vulkan Memory Allocator (VMA) Header Path](#25-vulkan-memory-allocator-vma-header-path)
   - [2.6 SDL2 vs SDL3 API Mismatches (Mouse & Window)](#26-sdl2-vs-sdl3-api-mismatches-mouse--window)
   - [2.7 NetworkClient Parsing & Unused Variable Warnings](#27-networkclient-parsing--unused-variable-warnings)
   - [2.8 ClientApp Header & Declaration Mismatches](#28-clientapp-header--declaration-mismatches)
   - [2.9 Vulkan Struct Zero-Initialization & Queue Family Accessors](#29-vulkan-struct-zero-initialization--queue-family-accessors)
   - [2.10 The 1-Second Runtime Crash (Shaders & TDR)](#210-the-1-second-runtime-crash-shaders--tdr)
   - [2.11 RmlUi Integration, Static Linking & Diagnostics](#211-rmlui-integration-static-linking--diagnostics)
   - [2.12 Real-Time Telemetry & Monospace HUD Subsystem](#212-real-time-telemetry--monospace-hud-subsystem)
   - [2.13 Hardware GPU Profiling via Vulkan Timestamp Queries](#213-hardware-gpu-profiling-via-vulkan-timestamp-queries)
   - [2.14 Zero-Latency Unlocked Framerate Presentation](#214-zero-latency-unlocked-framerate-presentation)
   - [2.15 240 FPS Frame Limiter (Startup Default) & Runtime Toggle (F3 / F1)](#215-240-fps-frame-limiter-startup-default--runtime-toggle-f3--f1)
   - [2.16 Client Crash on Exit (0xC0000005 in RmlUiRenderInterface::Shutdown)](#216-client-crash-on-exit-0xc0000005-in-rmluirenderinterfaceshutdown)
   - [2.17 Non-Blocking Asynchronous Resource Manager](#217-non-blocking-asynchronous-resource-manager-srccoreresourcemanager)
   - [2.18 World Entity Registry](#218-world-entity-registry-srccoreentityregistry)
   - [2.19 Subsystem Logging Architecture](#219-subsystem-logging-architecture-srccorelogger)
   - [2.20 glTF 2.0 Binary Mesh Importer](#220-gltf-20-binary-mesh-importer-srccoregltfimporter)
   - [2.21 Map Loading System & Format Specification](#221-map-loading-system--format-specification-srccoremaploader)
   - [2.22 MinGW-w64 AVX2 Stack Misalignment Crash (0xC0000005 in std::format)](#222-mingw-w64-avx2-stack-misalignment-crash-0xc0000005-in-stdformat)
   - [2.23 Jolt Physics Unregistered Trace Handler Crash (0x80000003 in AABBTreeBuilder)](#223-jolt-physics-unregistered-trace-handler-crash-0x80000003-in-aabbtreebuilder)
   - [2.24 6-DOF Freecam / Fly Mode & Map AABB Auto-Centering](#224-6-dof-freecam--fly-mode--map-aabb-auto-centering)
   - [2.25 Map Auto-Scaling, Procedural Tactical Textures & Fixed Ground Grid Plane](#225-map-auto-scaling-procedural-tactical-textures--fixed-ground-grid-plane)
   - [2.26 High-Performance Lock-Free CVar & Command Dispatch Architecture](#226-high-performance-lock-free-cvar--command-dispatch-architecture-srccoreconsolevariables)
   - [2.27 Dedicated Non-Blocking Stdin Reader for Headless 128 Hz Server](#227-dedicated-non-blocking-stdin-reader-for-headless-128-hz-server-srcserverserverconsoleinput)
   - [2.28 In-Game Quake-Style Developer Console Overlay with RmlUi](#228-in-game-quake-style-developer-console-overlay-with-rmlui-srcclientclientconsoleoverlay)
   - [2.29 Immediate-Mode 3D Debug Line Rendering Pass & Hitscan/Hitbox Visualizer](#229-immediate-mode-3d-debug-line-rendering-pass--hitscanhitbox-visualizer-srcclientrendererdebuglinepass)
   - [2.30 First-Person Viewmodel Rendering Pipeline & Procedural Sway](#230-first-person-viewmodel-rendering-pipeline--procedural-sway-srcclientrendererviewmodelrenderer)
   - [2.31 SDL3 Mutex API Evolution & LogCategory::Render Enum Compilation Fixes](#231-sdl3-mutex-api-evolution--logcategoryrender-enum-compilation-fixes)
   - [2.32 In-Game Console Vertical Text Collapse & Command Execution Freeze Fixes](#232-in-game-console-vertical-text-collapse--command-execution-freeze-fixes)
   - [2.33 Elimination of Arbitrary Map Rescaling & Transition to Standard SI Metric Units (1 Unit = 1 Meter)](#233-elimination-of-arbitrary-map-rescaling--transition-to-standard-si-metric-units-1-unit--1-meter)
   - [2.34 Metric Kinematic Standardization, View Aim Punch, Visible Muzzle Tracers & PCG Uniform Disc Spread](#234-metric-kinematic-standardization-view-aim-punch-visible-muzzle-tracers--pcg-uniform-disc-spread)
   - [2.35 Complete Rebuild: Decoupled Dual-System Weapon Architecture (System A Recoil + System B Spread Cone)](#235-complete-rebuild-decoupled-dual-system-weapon-architecture-system-a-recoil--system-b-spread-cone)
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

## 2. Complete Log of Historical Problems & Exact Fixes

Every problem encountered across the codebase is detailed below, including the root cause, files affected, and the concrete fix.

---

### 2.1 Build System & Ninja Migration
- **Problem**: Build times were slow using standard Makefiles / Visual Studio generator, and the user requested Ninja.
- **Root Cause**: Default generator on Windows MinGW was `MinGW Makefiles`.
- **Fix**: Configured CMake to generate Ninja build files:
  ```powershell
  cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
  ```

---

### 2.2 OpenSSL Missing / Crypto Backend (GNS)
- **Problem**:
  ```
  CMake Error at C:/mingw64/share/cmake-4.4/Modules/FindPackageHandleStandardArgs.cmake:290 (message):
    Could NOT find OpenSSL, try to set the path to OpenSSL root folder in the
    system variable OPENSSL_ROOT_DIR (missing: OPENSSL_CRYPTO_LIBRARY OPENSSL_INCLUDE_DIR)
  Call Stack (most recent call first):
    extern/GameNetworkingSockets/CMakeLists.txt:135 (find_package)
  ```
- **Root Cause**: `GameNetworkingSockets` attempts to find OpenSSL on the host system by default. On Windows, OpenSSL is rarely installed in MinGW by default, whereas Windows provides the native cryptographic library `bcrypt.dll`.
- **Fix**: In root `CMakeLists.txt` (or when invoking cmake), force GameNetworkingSockets to use Windows BCrypt:
  ```cmake
  set(USE_CRYPTO "BCrypt" CACHE STRING "" FORCE)
  set(GNS_FORCE_FETCH_DEPENDENCIES OFF CACHE BOOL "" FORCE)
  ```

---

### 2.3 JoltPhysics Include & API Signature Mismatches
- **Problem 1 (Include path)**:
  ```
  src/simulation/CollisionWorld.cpp:21:10: fatal error: Jolt/Physics/Collision/Body/BodyCreationSettings.h: No such file or directory
  ```
  - **Root Cause**: In current versions of JoltPhysics, `BodyCreationSettings.h` was moved to `Jolt/Physics/Body/BodyCreationSettings.h`.
  - **Fix in `CollisionWorld.cpp`**:
    ```cpp
    // Old: #include <Jolt/Physics/Collision/Body/BodyCreationSettings.h>
    #include <Jolt/Physics/Body/BodyCreationSettings.h>
    ```

- **Problem 2 (`JPH_PI` undeclared)**:
  ```
  error: 'JPH_PI' was not declared in this scope
  ```
  - **Root Cause**: Newer Jolt namespaces constants under `JPH::`.
  - **Fix**: Replace all instances of `JPH_PI` with `JPH::JPH_PI`.

- **Problem 3 (`MovementConfig` undeclared)**:
  ```
  error: 'MovementConfig' has not been declared
  ```
  - **Root Cause**: `MovementConfig.hpp` was not included in `CollisionWorld.cpp` or forward declared.
  - **Fix**: Added `#include "MovementConfig.hpp"` to `src/simulation/CollisionWorld.cpp`.

- **Problem 4 (`CastRay` & `CastShape` parameter mismatch)**:
  ```
  error: cannot convert 'JPH::SpecifiedObjectLayerFilter' to 'const JPH::BroadPhaseLayerFilter&'
  error: no matching function for call to 'JPH::NarrowPhaseQuery::CastRay'
  ```
  - **Root Cause**: `CastRay` and `CastShape` in modern Jolt take a `const JPH::BroadPhaseLayerFilter&` as an additional parameter before or alongside `ObjectLayerFilter`.
  - **Fix in `src/simulation/CollisionWorld.cpp`**: Added default `JPH::BroadPhaseLayerFilter{}` to narrowphase raycast and shape-cast queries:
    ```cpp
    m_physicsSystem->GetNarrowPhaseQuery().CastRay(
        ray, 
        collector, 
        JPH::BroadPhaseLayerFilter{}, 
        JPH::SpecifiedObjectLayerFilter(Layers::NON_MOVING)
    );
    ```

---

### 2.4 JoltPhysics & GNS Sign/Conversion Warnings (-Werror)
- **Problem**:
  ```
  error: conversion from 'unsigned int' to 'unsigned char:4' may change value [-Werror=conversion]
  error: conversion to 'unsigned int' ... may change the sign/value [-Werror=sign-conversion]
  ```
- **Root Cause**: The project enabled `-Wall -Wextra -Werror -Wconversion -Wsign-conversion` globally. JoltPhysics and Valve's GameNetworkingSockets public headers contain bitfields and template math that produce harmless conversion warnings.
- **Fix**:
  1. In `CMakeLists.txt`, set external library includes as `SYSTEM`:
     ```cmake
     target_include_directories(Jolt SYSTEM PUBLIC extern/JoltPhysics)
     target_include_directories(GameNetworkingSockets SYSTEM PUBLIC extern/GameNetworkingSockets/include)
     ```
  2. Inside `src/simulation/CollisionWorld.cpp` and `src/client/NetworkClient.cpp`, wrapped includes with diagnostic pragmas:
     ```cpp
     #if defined(__GNUC__) || defined(__clang__)
     #pragma GCC diagnostic push
     #pragma GCC diagnostic ignored "-Wconversion"
     #pragma GCC diagnostic ignored "-Wsign-conversion"
     #endif

     #include <Jolt/Jolt.h>
     // ... headers ...

     #if defined(__GNUC__) || defined(__clang__)
     #pragma GCC diagnostic pop
     #endif
     ```

---

### 2.5 Vulkan Memory Allocator (VMA) Header Path
- **Problem**:
  ```
  fatal error: vk_mem_alloc.h: No such file or directory
  Affects: VulkanContext.cpp, main.cpp, ClientApp.cpp, NetworkClient.cpp
  ```
- **Root Cause**: `CMakeLists.txt` contained `extern/VMA` as the search path, but the repository clone directory was named `extern/VulkanMemoryAllocator` (or `extern/VulkanMemoryAllocator/include`).
- **Fix**:
  1. Updated `CMakeLists.txt` include search:
     ```cmake
     if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/VulkanMemoryAllocator/include")
         include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/extern/VulkanMemoryAllocator/include")
     elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/VMA")
         include_directories(SYSTEM "${CMAKE_CURRENT_SOURCE_DIR}/extern/VMA")
     endif()
     ```
  2. In `src/client/renderer/VulkanContext.cpp`, guarded `VMA_IMPLEMENTATION`:
     ```cpp
     #define VMA_IMPLEMENTATION
     #pragma GCC diagnostic push
     #pragma GCC diagnostic ignored "-Wconversion"
     #pragma GCC diagnostic ignored "-Wsign-conversion"
     #pragma GCC diagnostic ignored "-Wunused-parameter"
     #pragma GCC diagnostic ignored "-Wmissing-field-initializers"
     #include <vk_mem_alloc.h>
     #pragma GCC diagnostic pop
     ```

---

### 2.6 SDL2 vs SDL3 API Mismatches (Mouse & Window)
- **Problem 1**:
  ```
  error: 'SDL_HINT_MOUSE_RELATIVE_MODE_WARP' was not declared in this scope; did you mean 'SDL_HINT_MOUSE_RELATIVE_MODE_CENTER'?
  Files: src/client/InputManager.cpp:19, src/client/ClientApp.cpp:170
  ```
  - **Root Cause**: In SDL3, `SDL_HINT_MOUSE_RELATIVE_MODE_WARP` was renamed to `SDL_HINT_MOUSE_RELATIVE_WARP_MOTION`.
  - **Fix**: Replaced with `SDL_SetHint(SDL_HINT_MOUSE_RELATIVE_WARP_MOTION, "1");`.

- **Problem 2**:
  ```
  error: 'SDL_SetRelativeMouseMode' was not declared in this scope; did you mean 'SDL_GetRelativeMouseState'?
  Files: src/client/ClientApp.cpp:180, 323
  ```
  - **Root Cause**: In SDL3, relative mouse mode is window-specific and takes the window pointer: `SDL_SetWindowRelativeMouseMode(SDL_Window* window, bool enabled)`.
  - **Fix**:
    ```cpp
    // Old: SDL_SetRelativeMouseMode(SDL_TRUE);
    SDL_SetWindowRelativeMouseMode(m_window, true);
    ```

---

### 2.7 NetworkClient Parsing & Unused Variable Warnings
- **Problem 1 (Unused variable)**:
  ```
  error: unused variable 'opt' [-Werror=unused-variable] in src/client/NetworkClient.cpp:31
  ```
  - **Root Cause**: `SteamNetworkingConfigValue_t opt;` was defined but never passed to `ConnectByIPAddress`.
  - **Fix**: Removed the unused variable `opt` or passed `nullptr, 0`.

- **Problem 2 (Missing inline definition for `ParseString`)**:
  ```
  error: inline function 'bool SteamNetworkingIPAddr::ParseString(const char*)' used but never defined
  ```
  - **Root Cause**: The method `ParseString` is declared inside `steamnetworkingtypes.h` but its inline implementation is located in `<steam/isteamnetworkingutils.h>`.
  - **Fix**: Added `#include <steam/isteamnetworkingutils.h>` to `NetworkClient.hpp` and `ServerMain.cpp`.

---

### 2.8 ClientApp Header & Declaration Mismatches
- **Problem 1 (`NetworkClient` does not name a type)**:
  ```
  ClientApp.hpp:65: error: 'NetworkClient' does not name a type
  ClientApp.cpp:284, 319, 401: error: 'm_networkClient' was not declared in this scope
  ```
  - **Root Cause**: `ClientApp.hpp` had only a forward declaration `class NetworkClient;` or was missing the include completely while containing a member `NetworkClient m_networkClient;` by value.
  - **Fix**: Added `#include "NetworkClient.hpp"` directly in `src/client/ClientApp.hpp`.

- **Problem 2 (Signed/Unsigned conversions in `Initialize` and `HandleResize`)**:
  ```
  ClientApp.cpp:227: error: conversion to 'uint32_t' from 'int' may change the sign of the result [-Werror=sign-conversion]
  ```
  - **Root Cause**: `SDL_GetWindowSize` outputs signed `int w, h`, while Vulkan extent struct members (`VkExtent2D`) require `uint32_t`.
  - **Fix**: Cast safely: `static_cast<uint32_t>(std::max(0, w))`.

---

### 2.9 Vulkan Struct Zero-Initialization & Queue Family Accessors
- **Problem 1 (Missing field initializers)**:
  ```
  ClientApp.cpp:194: error: missing initializer for member 'VkCommandPoolCreateInfo::pNext' [-Werror=missing-field-initializers]
  ClientApp.cpp:194: error: missing initializer for member 'VkCommandPoolCreateInfo::flags' [-Werror=missing-field-initializers]
  ClientApp.cpp:203: error: missing initializer for member 'VkCommandBufferAllocateInfo::pNext' [-Werror=missing-field-initializers]
  ```
  - **Root Cause**: Designated initializers without zeroing all fields triggered `-Wmissing-field-initializers` under GCC.
  - **Fix**: Zero-initialize before assigning:
    ```cpp
    VkCommandPoolCreateInfo poolInfo{};
    poolInfo.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    poolInfo.queueFamilyIndex = m_vulkanContext.GetQueueFamilies().graphicsFamily.value();
    poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    ```

- **Problem 2 (`GetGraphicsQueueFamily` member not found)**:
  ```
  ClientApp.cpp:196: error: 'class client::renderer::VulkanContext' has no member named 'GetGraphicsQueueFamily'
  ```
  - **Root Cause**: `VulkanContext` encapsulates queue families in a struct `QueueFamilyIndices` returned by `GetQueueFamilies()`.
  - **Fix**: Replaced `m_vulkanContext.GetGraphicsQueueFamily()` with `m_vulkanContext.GetQueueFamilies().graphicsFamily.value()`.

---

### 2.10 The 1-Second Runtime Crash (Shaders & TDR)
- **Symptoms**:
  ```
  PS C:\Users\PC\Desktop\TacticalShooterGame\build\bin> .\client.exe
  ==========================================================
    Tactical Shooter Client - 128 Hz Clustered Forward+
  ==========================================================
  [VulkanContext] Selected Discrete GPU: AMD Radeon RX 5700 XT
  [VulkanContext] Vulkan 1.3 pipeline initialized successfully with Mailbox presentation.
  [RenderPassForward] Created 4x MSAA RenderPass with direct swapchain subpass resolve.
  [ClusteredLighting] Clustered Forward+ buffers initialized. Grid: 120x68x24 (195840 total clusters).
  [ForwardRenderer] Initialized Forward+ pipeline (Double-buffered, 4x MSAA).
  [NetworkClient] Connecting to dedicated server at 127.0.0.1:27015...
  [ClientApp] Client application initialized successfully.
  (Game closes after 1 second)
  ```
- **Root Cause 1 (Missing SPIR-V Binaries)**:
  - Shaders were not compiled to `.spv` bytecode.
  - The binary directory `build/bin/shaders/` had no `.spv` files.
  - When `ForwardRenderer` or `ClusteredLighting` attempted to open `shaders/*.spv`, `std::ifstream` failed, causing `vkCreateShaderModule` to receive null data or trigger a crash.
- **Root Cause 2 (Descriptor Binding Index Mismatch in Fragment Shader)**:
  - In `src/client/renderer/ClusteredLighting.cpp`:
    - Binding 0: `clusterAABBBuffer`
    - Binding 1: `lightBuffer`
    - Binding 2: `lightGridBuffer`
    - Binding 3: `globalLightIndexListBuffer`
  - In `shaders/forward_opaque.frag`, if set 1 starts at binding 0:
    - Binding 0 (`lightBuffer`) binds to `LightGridBuffer`.
    - Floating-point coordinates of lights are read as `gridEntry.count`.
    - The fragment shader enters a loop of $> 1,000,000,000$ iterations per fragment.
    - Windows TDR (Timeout Detection and Recovery) hits after 1000ms–2000ms and kills `client.exe`.
- **Root Cause 3 (Missing Server on 127.0.0.1:27015)**:
  - `NetworkClient` attempts connection to `127.0.0.1:27015`.
  - If `server.exe` is not running, GNS reports connection failure after 1 second. If unhandled or queried improperly via `GetConnectionRealTimeStatus`, it triggers a crash.

---

### 2.11 RmlUi Integration, Static Linking & Diagnostics
- **Problem 1 (Shadow Warnings in RmlUi Headers with `-Werror=shadow`)**:
  - `RmlUi/Core/ObserverPtr.h:103`, `Vector2.inl:12`, `Rectangle.h:82`, `Animation.h:35` produce shadow warnings.
  - **Fix**: Wrapped RmlUi includes in `#pragma GCC diagnostic push/pop` ignoring `-Wshadow`, `-Wconversion`, and `-Wsign-conversion`. In `CMakeLists.txt`, compiled RmlUi without strict warning-as-error flags.
- **Problem 2 (Undefined symbols with `__imp_` prefix at link time)**:
  - Linker failed resolving `__imp_` symbols for `Rml::CreateContext`, `Rml::Initialise`, etc.
  - **Root Cause**: RmlUi was built as a static library (`BUILD_SHARED_LIBS=OFF`), but consumer translation units did not define `RMLUI_STATIC_LIB`, expecting DLL imports.
  - **Fix**: Added `target_compile_definitions(client PRIVATE RMLUI_STATIC_LIB)` and linked `rmlui_core` in root `CMakeLists.txt`.
- **Problem 3 (Invisible UI / Font & Color Parsing)**:
  - Telemetry HUD rendered invisible or blank.
  - **Root Cause A (Color parsing)**: RmlUi's `rgba()` parser expects 0–255 integer alpha or percentages. Float alphas like `0.85` truncated to `0` (completely transparent).
  - **Fix A**: Converted all colors to 8-digit hexadecimal notation (`#0a0e14e6`, `#00e5ff66`, `#00ff88`).
  - **Root Cause B (Non-coherent GPU memory on AMD GPUs)**: Staging buffers allocated via VMA on discrete AMD GPUs were not flushed before execution, leaving vertex/texture buffers blank in VRAM.
  - **Fix B**: Added `vmaFlushAllocation` in `CompileGeometry` and `GenerateTexture` before buffer transfers.
  - **Root Cause C (Font-family format)**: `font-family: "Roboto Mono", monospace;` failed because RmlUi does not support comma-separated font fallback lists.
  - **Fix C**: Set font-family explicitly to `"Roboto Mono"`.

---

### 2.12 Real-Time Telemetry & Monospace HUD Subsystem
- **Implementation**:
  - Built `src/client/PerformanceMetrics.hpp` / `.cpp` to maintain a 120-frame rolling window calculating average FPS, instantaneous frame time, and 99th-percentile (1% Lows) frame times, alongside network health metrics (RTT, packet loss, bandwidth).
  - Built `src/client/ui/TelemetryHUD.hpp` / `.cpp` with RmlUi DataModel `"metrics"` binding variables (`fps`, `fps_limit`, `frame_time`, `one_percent_low`, `cpu_time`, `gpu_time`, `ui_time`, `rtt`).
  - Created `assets/ui/perf_metrics.rml` and `assets/ui/perf_metrics.rcss` pinned to top-right with tactical styling.
  - Visual updates are throttled to 10 Hz (100 ms) in `ClientApp::Run()` to keep the UI decoupled, stable, and readable without per-frame string allocation overhead.

---

### 2.13 Hardware GPU Profiling via Vulkan Timestamp Queries
- **Implementation**:
  - Added `src/client/renderer/GpuProfiler.hpp` / `.cpp` with double-buffered query pools (64 timestamp query slots).
  - Measures true GPU execution time of the forward geometry & lighting passes without stalling CPU execution.
  - Calibrated using `vkGetPhysicalDeviceProperties` timestamp period (`timestampPeriod` ns per tick).

---

### 2.14 Zero-Latency Unlocked Framerate Presentation
- **Problem**: Framerate was pegged at 240 FPS with display queue latency.
- **Root Cause**: `VulkanContext::CreateSwapchain` selected `VK_PRESENT_MODE_MAILBOX_KHR`, which synchronizes image presentation with the monitor's V-Blank interval (240 Hz display).
- **Fix**: Configured swapchain presentation to select `VK_PRESENT_MODE_IMMEDIATE_KHR` by default. Presentation requests are executed immediately without waiting on V-Blank cycles, eliminating swapchain display queue delay and maximizing frame throughput.

---

### 2.15 240 FPS Frame Limiter (Startup Default) & Runtime Toggle (`F3` / `F1`)
- **Implementation**:
  - Competitive shooters require consistent frametimes without VSync queue latency.
  - Implemented a microsecond-accurate hybrid CPU frame limiter in `ClientApp.cpp`:
    - Yields thread execution quantum (`std::this_thread::yield()`) when far from the target time (> 1.5 ms).
    - Spins with x86 CPU pause (`_mm_pause()`) for the sub-millisecond remainder.
  - Default startup limit set to **240 FPS** running on top of Immediate mode.
  - Bound key **`F3`** (and **`F1`**) to toggle between **240 FPS** and **UNLIMITED** (uncapped).
  - Added `fps_limit` binding to the HUD, displaying `Limit: 240 [F3]` or `Limit: UNLIMITED [F3]` in real-time.

---

### 2.16 Client Crash on Exit (`0xC0000005` in `RmlUiRenderInterface::Shutdown`)
- **Symptoms**:
  - Pressing `ESC` to exit resulted in an access violation:
    ```text
    SOFTWARE_NX_FAULT_INVALID_POINTER_EXECUTE_c0000005_client.exe!client::renderer::RmlUiRenderInterface::Shutdown
    Attempt to execute non-executable address 00007ffc7f2df410
    ```
- **Root Cause**:
  - Double shutdown: `main()` called `app.Shutdown()` explicitly, and on function exit, `app.~ClientApp()` invoked `Shutdown()` a second time.
  - `RmlUiRenderInterface::Shutdown()` destroyed resources but did not reset `m_device = VK_NULL_HANDLE`.
  - During the second shutdown pass, `m_vulkanContext` had already destroyed the Vulkan device. `RmlUiRenderInterface::Shutdown()` checked `if (m_device != VK_NULL_HANDLE)` (true) and called `vkDeviceWaitIdle(m_device)` on a freed driver dispatch table.
- **Fix**:
  - Added `bool m_isShutdown{false}` guard in `ClientApp.hpp` and `ClientApp::Shutdown()` to guarantee single execution.
  - Nullified `m_device`, `m_allocator`, `m_commandPool`, and `m_graphicsQueue` to `VK_NULL_HANDLE` in `RmlUiRenderInterface::Shutdown()`.
  - Nullified destroyed synchronization primitives (`m_imageAvailableSemaphores`, `m_renderFinishedSemaphores`, `m_inFlightFences`).

---

### 2.17 Non-Blocking Asynchronous Resource Manager (`src/core/ResourceManager`)
- **Implementation**:
  - Created `src/core/ResourceManager.hpp` / `.cpp` to manage texture and mesh assets for the 128 Hz engine.
  - Features generational `ResourceHandle` (`uint32_t id; uint32_t generation;`), guaranteeing safe access and invalidation on recycling.
  - CPU-side file I/O and decoding (BMP/TGA/Wavefront OBJ) runs on detached background threads without blocking prediction or render loops.
  - Main-thread drains completion queue via `ProcessCompletedLoads()` to perform device-local VMA staging copies, image view creation, and pipeline transitions.
  - Implemented path deduplication, reference counting, and deferred GPU destruction with a 3-frame safety countdown via `ProcessPendingDestructions(currentFrameIndex)`.

---

### 2.18 World Entity Registry (`src/core/EntityRegistry`)
- **Implementation**:
  - Created `src/core/EntityRegistry.hpp` / `.cpp` for non-player world objects (spawn points, weapon pickups, trigger volumes, doors, static props).
  - Fixed-capacity pool (`MAX_ENTITIES = 1024`) backed by flat parallel arrays and a contiguous free-list.
  - Zero dynamic heap allocations on the hot path.
  - Component storage using POD types (`TransformComponent`, `SpawnPointComponent`, `TriggerVolumeComponent`, `PickupComponent`, `StaticPropComponent`, `DoorComponent`) indexed by `EntityId.index` with `std::bitset<8>` component masks.
  - High-water mark tracking and strictly ascending iteration order (`ForEach`) ensuring 100% deterministic simulation order.

---

### 2.19 Subsystem Logging Architecture (`src/core/Logger`)
- **Implementation**:
  - Created `src/core/Logger.hpp` / `.cpp` using pure C++20 standard library (dependency-free).
  - Supports `LogLevel` (`Trace`, `Debug`, `Info`, `Warn`, `Error`, `Fatal`) and `LogCategory` (`General`, `Net`, `Physics`, `Render`, `Resource`, `Sim`, `Entity`).
  - Short-circuiting macros (`LOG_TRACE`, `LOG_DEBUG`, `LOG_INFO`, `LOG_WARN`, `LOG_ERROR`, `LOG_FATAL`) check minimum level before evaluating arguments, guaranteeing zero allocations when filtered out.
  - Thread-safe dual sink: stdout/stderr and rotating timestamped log files in `logs/` directory. String formatting is executed outside the sink lock to minimize mutex contention. `LOG_FATAL` forces immediate flush.

---

### 2.20 glTF 2.0 Binary Mesh Importer (`src/core/GltfImporter`)
- **Implementation**:
  - Integrated single-header `extern/cgltf/cgltf.h` (MIT licensed, zero transitive dependencies).
  - Created `src/core/GltfImporter.hpp` / `.cpp` converting binary `.glb` files into engine runtime `Vertex` format (16-byte aligned: position, normal, uv, color) and 32-bit index buffers.
  - Parses POSITION, NORMAL, TEXCOORD_0 accessors with automatic fallback defaults and logging warnings when attributes are absent.
  - Upconverts 8-bit/16-bit indices to uint32, resolves base color texture paths relative to the `.glb` file, and reports errors cleanly without throwing or crashing.
  - Added `ImportGltfMeshAll(const std::string& glbPath)` combining all meshes and primitives across the entire `.glb` scene graph into a unified continuous vertex and index stream, offsetting index streams by running vertex counts to enable direct static map loading and synchronized Jolt collision.

---

### 2.21 Map Loading System & Format Specification (`src/core/MapLoader`)
- **Implementation**:
  - Integrated header-only `extern/nlohmann/json.hpp` (v3.11.3, MIT licensed) for human-editable JSON map parsing.
  - Authored comprehensive format specification in `docs/MapFormat.md` defining JSON manifest schema (version, mapName, staticGeometry, entities array) and 16-byte binary geometry layout (`GeometryFileHeader`, magic `0x4D475354` / `"TSGM"`).
  - Created `src/core/MapLoader.hpp` / `.cpp` populating three major systems from a single map file:
    1. `simulation::CollisionWorld::LoadStaticMesh()`: Static geometry for Jolt physics and hitscan queries via `LoadStaticGeometryBinary()`.
    2. `core::EntityRegistry::CreateEntity()`: Deterministic entity instantiation in exact file order (`spawn_point`, `trigger_volume`, `pickup`, `static_prop`).
    3. `core::ResourceManager::LoadMesh()` & `LoadTexture()`: Visual mesh and texture GPU streaming for client-side static props.
  - **Headless Server Decoupling**: Wrapped `ResourceManager` and `LoadMapClient` in `#ifndef HEADLESS_SERVER`, allowing `server.exe` to compile with zero Vulkan dependencies while `client.exe` loads full visual and physical assets.
  - Implemented strict error handling and version validation (`kSupportedMapFormatVersion = 1`), reporting descriptive failure messages through `MapLoadResult` without throwing exceptions or corrupting world state.

---

### 2.22 MinGW-w64 AVX2 Stack Misalignment Crash (0xC0000005 in `std::format`) [GCC PR target/54412]
- **Problem**:
  - `client.exe` crashed with an Access Violation (`0xC0000005` / general protection fault) inside `std::format` (`std::__format::_Formatting_scanner::_M_format_arg`) during `ImportGltfMeshAll`.
  - The crash occurred on the AVX aligned-move instruction:
    `vmovdqa ymmword ptr [rbp-50h], ymm0 ss:000000ed'a0ff6fd0=60`
  - Memory address `0x000000eda0ff6fd0` is aligned to 16 bytes (`0xD0 / 16 = 13`), but NOT aligned to 32 bytes (`0xD0 / 32 = 6.5`). `VMOVDQA` strictly requires 32-byte alignment, generating a hardware `#GP(0)` fault.
- **Root Cause (GCC PR target/54412)**:
  - This is an unfixed 12-year-old GCC bug on 64-bit Windows (*"minimal 32-byte stack alignment with -mavx on 64-bit Windows"*) present across GCC 4.8 through GCC 16.
  - Windows x64 ABI guarantees 16-byte stack alignment.
  - Jolt Physics defaults `USE_AVX2=ON`, exporting `-mavx2 -mbmi -mpopcnt -mlzcnt -mf16c -mfma` to all downstream targets linking it.
  - When `-mavx2` is active, GCC's C++20 `std::format` implementation uses 256-bit YMM registers with `vmovdqa` for `std::basic_format_arg` union copying, ignoring 16-byte stack boundaries and dropping dynamic alignment within inlined template frames.
- **Fix**:
  - Configured Jolt Physics in `CMakeLists.txt` to use **SSE4.2** (`USE_AVX2=OFF`, `USE_AVX=OFF`, `USE_SSE4_2=ON`, `USE_SSE4_1=ON`) on MinGW Windows builds.
  - SSE4.2 uses 128-bit XMM registers (requiring 16-byte alignment), which matches the native Windows x64 ABI perfectly. This completely prevents GCC from emitting 256-bit `vmovdqa` instructions, permanently eliminating PR 54412 crashes without any loss of physics fidelity.
  - Kept `-mstackrealign` in `project_warnings_and_optimizations` and suppressed per-primitive warning spam in `GltfImporter.cpp`.

---

### 2.23 Jolt Physics Unregistered Trace Handler Crash (0x80000003 in `AABBTreeBuilder`)
- **Problem**:
  - `client.exe` crashed with `0x80000003 (EXCEPTION_BREAKPOINT)` during `CollisionWorld::LoadStaticMesh` when constructing the static collision mesh for `testMap.glb`:
    ```
    [00] JPH::Factory::GetAllClasses
    [01] JPH::AABBTreeBuilder::BuildInternal
    ...
    [16] simulation::CollisionWorld::LoadStaticMesh
    [17] client::ClientApp::Initialize
    ```
- **Root Cause**:
  - Downloaded glTF map assets typically contain intersecting, coplanar, or degenerate triangles.
  - When Jolt's `AABBTreeBuilder` encounters overlapping triangles that cannot be neatly split along standard coordinate planes, it emits an informational diagnostic message:
    `JPH_IF_DEBUG(Trace("AABBTreeBuilder: Doing random split for %d triangles...", ...))`
  - By default, Jolt’s internal default trace callback (`DummyTrace` in `IssueReporting.cpp`) is implemented as:
    ```cpp
    static void DummyTrace(...) { JPH_ASSERT(false); }
    ```
  - Because `JPH::Trace` was never overridden by the application, any routine informational trace from Jolt instantly fired `JPH_ASSERT(false)`, generating an `int 3` debug breakpoint and crashing the client.
- **Fix**:
  - Implemented and registered custom `JoltTraceImpl` and `JoltAssertFailedImpl` functions during `CollisionWorld` initialization (`EnsureJoltGlobalInit()` in `src/simulation/CollisionWorld.cpp`).
  - Routes Jolt trace messages to `LOG_DEBUG(core::LogCategory::Physics, "[Jolt] ...")` and returns `false` from `JPH::AssertFailed` to prevent debug breakpoint crashes during mesh acceleration tree construction.

---

### 2.24 6-DOF Freecam / Fly Mode & Map AABB Auto-Centering
- **Context & Problem**:
  - Downloaded `.glb` 3D map models often have coordinate origins offset from `(0, 0, 0)` or elevation differences. Spawning the player at default coordinates caused the player character to fall infinitely into the void under kinematic gravity.
  - Furthermore, `cam.zFar` was previously capped at `2000.0f` units (~20-50m), meaning large or offset maps were clipped by the camera far plane before the player could see them.
- **Implementation**:
  - **Map AABB Computation**: When loading real map models in `ClientApp::Initialize()`, computes the axis-aligned bounding box (`minX..maxX`, `minY..maxY`, `minZ..maxZ`) and centers spawn position above the map (`m_mapCenter.z + 120.0f`).
  - **Extended Far Plane**: Increased `cam.zFar` to `25000.0f` (and `cam.zNear` to `0.5f`) in `ClientApp::Render()` to ensure vast view distances across large 3D environments without geometry clipping.
  - **Map Illumination & Visibility**:
    - **Disabled Backface Culling**: Set `rasterizer.cullMode = VK_CULL_MODE_NONE` in `ForwardRenderer.cpp`, ensuring all indoor walls, ceilings, stairs, and double-sided map geometry are visible from any angle.
    - **Brightened Ambient Lighting**: Elevated ambient baseline multiplier in `ForwardRenderer.cpp` from `0.25 * 0.15 = 0.0375` (pitch black) to `0.85 * 0.15 * 5.5 = ~0.83` daytime illumination, preventing unlit surfaces from blending into the void.
    - **Atmospheric Sky Color**: Updated Vulkan renderpass clear color to `(0.14, 0.18, 0.26)`, providing a visible sky horizon for depth perception.
    - **Dynamic Scene Lights**: Configured high-altitude sunlight (80,000 unit radius), core map fill light, and a dynamic 25,000-unit headlight anchored to the camera view position every frame.
  - **On-Screen Navigation HUD**:
    - Extended RmlUi `perf_metrics.rml` and `TelemetryHUD` to display real-time navigation telemetry:
      - Active Mode: `FREE FLY (Noclip)` vs `WALK (Physics)`
      - Exact 3D Position: `X`, `Y`, `Z`
      - Camera View Angles: `Pitch`, `Yaw`
      - Map Center & Distance: Euclidean distance to map center + `[H]` teleport prompt
      - Flight Controls Reminder & Speedometer
  - **6-DOF Freecam / Fly Mode**:
    - **Toggle Key**: Press **`V`** or **`F4`** to toggle between normal player kinematic physics and free flight mode (enabled by default on custom maps).
    - **Movement**:
      - `W` / `S`: Fly forward / backward in 3D along crosshair direction (pitch up/down).
      - `A` / `D`: Strafe left / right.
      - `Space`: Ascend vertically (+Z).
      - `Left Ctrl` / `C`: Descend vertically (-Z).
      - `Left Shift`: Turbo sprint boost (3.5x speed).
      - `Left Alt`: Precision slow crawl (0.25x speed).
      - `Mouse Wheel`: Dynamically increase or decrease fly speed (clamped 50 to 50,000 u/s).
      - `H` / `F5`: Instantly teleport back to map center elevation.
    - Bypasses gravity, acceleration limits, and ground checks; zeros residual momentum so the camera hovers completely stationary when input stops.

---

### 2.25 Map Auto-Scaling, Procedural Tactical Textures & Fixed Ground Grid Plane
- **Problem**:
  - Downloaded `.glb` 3D maps authored in meters (e.g. $Y \in [-8, 8]$, spanning only 16 units) appeared miniature next to the 72-unit player capsule.
  - The model lacked explicit textures in the forward renderer pipeline, rendering as a flat, untextured white silhouette.
  - Missing floor outside the building caused the player to fall into the void when walking off-mesh.
- **Implementation**:
  - **Auto-Scaling to Game Units**:
    - Detected models exported in meters (`rawMaxSpan < 100.0f`) and applied a `60.0f` scale factor ($1\text{m} = 60\text{ units}$, aligning with the 72-unit / 1.8m player height).
    - Centered the map horizontally at $(0, 0)$ and aligned the bottom flush with the ground at $Z = 0$.
    - Scaled both graphics vertices and Jolt static collision triangles simultaneously.
  - **Procedural Tactical Texturing & Material Extraction**:
    - In `GltfImporter.cpp`, added extraction of `cgltf_attribute_type_color` and `prim.material->pbr_metallic_roughness.base_color_factor`.
    - For models without vertex colors or white materials, applied orientation-based tactical surface materials:
      - **Floors / Top Surfaces ($N_z > 0.6$)**: Dark tactical charcoal with 40-unit checkerboard tile variation (`#3e444e` / `#343942`).
      - **Ceilings ($N_z < -0.6$)**: Industrial dark metal (`#262a30`).
      - **North/South Walls**: Architectural light concrete stone with directional contrast (`#8e9096` / `#7e8086`).
      - **East/West Walls**: Tactical steel grey (`#747779` / `#66696b`).
  - **Fixed Testing Ground with Grid Lines**:
    - Implemented `BuildTestingGroundGrid()` generating a massive $5000 \times 5000$ unit testing arena at $Z = 0$ with 100-unit cell divisions.
    - Features high-contrast border lines (`#465262`), major grid lines every 500 units (`#00b4dc` cyan), red-orange $X$-axis line, and green $Y$-axis line.
    - Registered with both `m_arenaMesh` (Vulkan Forward+) and `m_collisionWorld` (Jolt Physics), allowing the player to walk, jump, and test movement anywhere on the ground.
---

### 2.26 High-Performance Lock-Free CVar & Command Dispatch Architecture (`src/core/ConsoleVariables`)
- **Context & Architecture**:
  - In a 128 Hz competitive simulation engine, reading runtime configuration parameters (physics constants, client prediction toggles, network interpolation lerp ratios, mouse sensitivity) from mutable CVars occurs thousands of times per second across multiple concurrent threads (simulation, render, network).
  - Conventional approaches using `std::unordered_map` lookups guarded by `std::mutex` cause heavy thread contention, cache invalidations, and frame stalls, which are unacceptable for deterministic competitive simulation.
- **Implementation**:
  - **Lock-Free Hot-Path Reads**:
    - Numeric values are stored directly as `std::atomic<bool>`, `std::atomic<int32_t>`, and `std::atomic<float>`. Reads invoke `.load(std::memory_order_relaxed)` with zero locking and zero memory allocations.
    - String CVars use a double-buffered array `char m_stringBuffers[2][64]` with an atomic index `std::atomic<uint32_t> m_activeStringIdx`. Readers fetch the active index via `acquire` semantics and read directly from fixed buffer memory without heap allocations.
  - **Compile-Time / Constexpr Case-Insensitive FNV-1a Hashing**:
    - Implemented `constexpr uint32_t HashCVarName(std::string_view str)` performing ASCII lowercase folding and 32-bit FNV-1a hashing. Provides $O(1)$ fast lookups in `CVarRegistry` without string comparison overhead or case sensitivity bugs.
  - **Zero-Allocation Tokenizer**:
    - `CommandArgs` parses whitespace-delimited argument strings (supporting quoted tokens `"..."`) into a fixed array `std::array<std::string_view, 16>` with zero dynamic heap allocations.
  - **Flags & Networking Replication Support**:
    - `CVAR_CHEAT`: Gated by `sv_cheats`. Cannot be modified in multiplayer unless `sv_cheats` is enabled.
    - `CVAR_ARCHIVE`: Flagged for persistence to configuration files (`autoexec.cfg`).
    - `CVAR_REPLICATED`: Automatically queued to `CVarRegistry::QueueReplication` upon server-side changes and serialized via `ReplicatedCvarChange` packets for client synchronization.
  - **Built-In Engine Commands & Variables**:
    - Registered essential engine commands (`help` / `cvarlist`, `find <term>`, `echo`, `reset <name>`, `toggle <name>`, `quit` / `exit`).
    - Standard engine variables: `sv_cheats`, `r_drawdebuglines`, `r_drawhitboxes`, `r_drawcollision`, `r_fov`, `sensitivity`, `fps_max`, `cl_predict`, `net_fakelag`, `net_fakeloss`.

---

### 2.27 Dedicated Non-Blocking Stdin Reader for Headless 128 Hz Server (`src/server/ServerConsoleInput`)
- **Problem**:
  - The dedicated server (`server.exe`) runs headless in a terminal, executing a strict 128 Hz fixed-timestep loop (`ServerMain.cpp`).
  - Standard console input functions like `std::getline(std::cin, line)` block the calling thread synchronously until the user presses Enter.
  - Calling `std::cin` on the main loop thread stalled the entire 128 Hz simulation tick, causing connected client timeouts and massive server tick rate drops down to 0 FPS.
- **Architecture & Implementation**:
  - **Dedicated Reader Thread**:
    - Spawns a dedicated background worker thread (`g_readerThread`) in `server::StartConsoleInput()` running `ReaderThreadFn()`.
    - The worker thread blocks on `std::getline(std::cin, line)` independently without affecting the main simulation loop.
    - Once a full line is read, it pushes the line into a thread-safe queue (`std::queue<std::string> g_lineQueue`) guarded by `g_queueMtx`.
  - **Zero-Overhead Main-Thread Batch Draining**:
    - In `server::PollConsoleInput()` (called once per tick from `ServerMain.cpp`):
      - Employs a relaxed empty pre-check to bypass mutex locking entirely when no input is pending.
      - When input exists, performs an instant `std::swap(local, g_lineQueue)` under a single brief mutex lock, draining all accumulated lines simultaneously.
      - Dispatches drained lines to `core::ExecuteCommand(cmd)` on the main thread, ensuring all state mutations occur safely on the simulation thread.
  - **Clean Shutdown & CRT Unblocking**:
    - Simply setting an atomic bool does not unblock `std::getline()` because the thread remains blocked in a kernel read on stdin.
    - `server::StopConsoleInput()` flushes stdin and calls `_close(0)` (CRT handle closing) on Windows (or `close(0)` on POSIX) to inject an immediate EOF into the standard input stream.
    - This forces `std::getline` to return `false` immediately, allowing the background thread to exit cleanly and join before process termination.

---

### 2.28 In-Game Quake-Style Developer Console Overlay with RmlUi (`src/client/ClientConsoleOverlay`)
- **Problem**:
  - Developers and players require an in-game console overlay for changing CVars (`r_drawhitboxes 1`, `sensitivity 0.03`), inspecting telemetry, and viewing engine logs without switching windows.
  - Creating a separate Vulkan rendering context for the console would incur heavy memory duplication and sync overhead.
- **Architecture & Implementation**:
  - **Single RmlUi Context Integration**:
    - Directly loads `assets/ui/console.rml` into the existing `Rml::Context*` (`main`) already managed by the client application.
    - Document spans the top 40% of the viewport as a tactical drop-down HUD panel.
  - **Rich Tactical Styling (`assets/ui/console.rcss`)**:
    - Semi-transparent dark background (`rgba(16, 18, 24, 0.94)`) with high-contrast cyan accent borders (`#00e5ff`).
    - Crisp monospace typography (`RobotoMono-Regular.ttf`) with custom dark scrollbars and prompt glyphs (`>`).
    - Semantic color-coding for engine log levels:
      - `log-debug` / `log-trace`: Slate grey (`#8a99a8`)
      - `log-info`: Crisp off-white (`#e6edf3`)
      - `log-warn`: Amber gold (`#f1c40f`)
      - `log-error`: Crimson coral (`#e74c3c`)
      - `log-fatal`: Neon magenta (`#ff007f`)
      - `log-cmd`: High-visibility cyan (`#00e5ff`)
      - `log-result`: Emerald green (`#2ecc71`)
  - **Thread-Safe Log Interception & DOM Protection**:
    - `Logger::WriteLog` is invoked across multiple threads (network, asset loader, simulation, render). RmlUi's DOM is not thread-safe.
    - `ClientConsoleOverlay` registers a log sink via `core::RegisterLogSink`. The callback pushes up to 512 pending lines into a ring buffer guarded by `SDL_Mutex`.
    - Drains queued lines into RmlUi elements on the main thread during `ProcessEvent` / frame updates, completely preventing multi-threaded DOM corruption.
  - **Command Navigation & Input Capture**:
    - Toggled using **Mouse Middle Button**, **`C`** (opens when closed), Grave/Tilde (**`~`** / `` ` ``), or **`F2`**.
    - When open: Disables SDL3 relative mouse mode (`SDL_SetWindowRelativeMouseMode(m_window, false)`), displays OS hardware cursor (`SDL_ShowCursor()`), enables text input events (`SDL_StartTextInput(m_window)`), automatically calls `Focus()` on `#console-input`, and suppresses player movement, camera rotation, and firing.
    - When closed: Re-enables relative mouse capture (`SDL_SetWindowRelativeMouseMode(m_window, true)`), hides OS cursor, and disables text input (`SDL_StopTextInput(m_window)`).
    - Closing console: Can be closed with **Mouse Middle Button**, **`ESC`** (closes overlay cleanly without closing the game), or **`~`**.
    - Key routing: Full alphanumeric A-Z, 0-9, space, numpad, symbols, and navigation keys mapped to RmlUi; full 64-slot ring buffer for Up/Down arrow command history browsing.
    - Aesthetic: Sleek pure dark/black tactical theme with neutral borders and high-contrast white text.

---

### 2.29 Immediate-Mode 3D Debug Line Rendering Pass & Hitscan/Hitbox Visualizer (`src/client/renderer/DebugLinePass`)
- **Problem**:
  - Tuning competitive movement, hit registration, and projectile physics requires real-time 3D spatial visualization of bounding boxes, hitboxes, collision meshes, and shot trajectories.
  - Dynamically rebuilding Vulkan static vertex buffers every frame caused pipeline stalls and memory fragmentation.
- **Architecture & Implementation**:
  - **Double-Buffered Host-Visible Ring Buffers**:
    - Pre-allocates two 64 KB host-visible, coherent vertex buffers (`VmaAllocation` with `VMA_MEMORY_USAGE_CPU_TO_GPU`), accommodating up to 4096 debug vertices (2048 lines) per frame with zero dynamic heap allocation during gameplay.
  - **Custom Vulkan Pipeline (`shaders/debug_line.*`)**:
    - Renders directly with `VK_PRIMITIVE_TOPOLOGY_LINE_LIST` and 4x MSAA within the forward render pass.
    - Packed 16-byte vertex layout: `simulation::Vec3 pos` (12 bytes) + `uint32_t color` (RGBA8 UNORM packed, 4 bytes).
    - Configured depth bias (`depthBiasEnable = VK_TRUE`, constant factor `-1.0f`, slope factor `-1.0f`) to prevent z-fighting against world geometry.
  - **Dynamic & Persistent Visualizers**:
    - **Oriented Bounding Boxes (OBB)** & Player Hitboxes (`r_drawhitboxes 1`): Visualizes head, torso, and limb hitboxes with color coding.
    - **Static & Dynamic Collision Meshes** (`r_drawcollision 1`): Renders wireframe meshes of Jolt static map colliders in tactical orange (`#ff8c00`).
    - **Persistent Hitscan Traces**: When a shot is fired, queues a 2.0-second persistent tracer line (Emerald Green for verified hit, Coral Red for miss).
    - **Swept Kinematic Capsules**: Renders jump and landing kinematic sweep trajectories in Cyan.

---

### 2.30 First-Person Viewmodel Rendering Pipeline & Procedural Sway (`src/client/renderer/ViewModelRenderer`)
- **Context & Architecture**:
  - Competitive tactical shooters require high-fidelity weapon viewmodels that never clip into walls or map geometry, with smooth procedural animations for weapon inertia, movement bobbing, and recoil.
- **Implementation**:
  - **Dedicated Viewmodel Render Pass**:
    - Implemented `ViewModelRenderer` using an independent FOV (typically 65-70°) and custom near/far projection matrix, rendering on top of the world scene without world-geometry intersection.
  - **Procedural Motion Dynamics**:
    - Tracks raw mouse deltas (`mouseX`, `mouseY`) and 2D player velocity (`speed2D`).
    - Applies smooth damped spring inertia:
      - Rotational sway responding to rapid mouse turns.
      - Harmonic walking bobbing synchronized with player footsteps.
      - Return-to-center spring dynamics preventing unnatural drift.
  - **High-Performance Vulkan Texture Upload (`VulkanTextureUpload`)**:
    - Handles asynchronous staging of 32-bit RGBA pixel textures via host-visible staging buffers.
    - Transitions images from `VK_IMAGE_LAYOUT_UNDEFINED` -> `VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL` -> `VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL` via pipeline memory barriers.
    - Generates 2D image views with linear samplers for PBR weapon shaders.

---

### 2.31 SDL3 Mutex API Evolution & `LogCategory::Render` Enum Compilation Fixes
- **Problem 1 (`LogCategory::Renderer` vs `LogCategory::Render`)**:
  - `DebugLinePass.cpp` and `ClientApp.cpp` failed compilation with `'Renderer' is not a member of 'core::LogCategory'`.
  - **Root Cause**: `src/core/Logger.hpp` defines the enum value as `LogCategory::Render` (abbreviated `[RNDR]`), whereas several newly authored files referenced the non-existent name `Renderer`.
  - **Fix**: Replaced all instances of `core::LogCategory::Renderer` with `core::LogCategory::Render`.
- **Problem 2 (SDL3 `SDL_LockMutex` return type change)**:
  - `ClientConsoleOverlay.cpp` encountered compilation errors comparing the result of `SDL_LockMutex(...) != 0`.
  - **Root Cause**: In SDL2, `SDL_LockMutex` returned an `int` error code (`0` on success). In SDL3, `SDL_LockMutex` returns `void` and cannot be compared or evaluated in boolean expressions.
  - **Fix**: Updated `ClientConsoleOverlay.cpp` to invoke `SDL_LockMutex(m_pendingMtx)` directly without integer comparisons.
- **Problem 3 (Unresolved `OnLogLine` member function stub)**:
  - `ClientConsoleOverlay.cpp` produced an orphaned `no declaration matches` error for `OnLogLine`.
  - **Root Cause**: An earlier prototype declared `OnLogLine` in the header, but the implementation used an inline stateless lambda registered directly with `core::RegisterLogSink`.
  - **Fix**: Cleaned up the header prototype and removed the unused stub in the source file.
- **Problem 4 (Missing `core/Logger.hpp` inclusion)**:
  - `ClientConsoleOverlay.hpp` caused `'core' has not been declared` when parsing `core::LogLevel`.
  - **Fix**: Added `#include "core/Logger.hpp"` to `ClientConsoleOverlay.hpp` and updated `CMakeLists.txt` include directories and warning overrides.

---

### 2.32 In-Game Console Vertical Text Collapse & Command Execution Freeze Fixes
- **Problem 1 (Console Output Collapsing into 1-Character-Wide Vertical Strip)**:
  - When log output filled the console, the text collapsed into single-character vertical lines (each character wrapping onto its own line).
  - **Root Cause**:
    1. RmlUi's layout engine automatically enables `scrollbarvertical` when content overflows. Because `console.rcss` had no explicit width rule for `scrollbarvertical`, the scrollbar container defaulted to 100% of the available box width, reducing the remaining content width to 0 pixels.
    2. Combined with `word-break: break-all;`, a zero-width content box forced every individual glyph onto a new line.
    3. `#console-output` relied on `position: absolute; top: 22px; bottom: 26px;` without explicit height, which RmlUi's layout cannot properly compute when nested in dynamic containers.
  - **Fix**:
    1. Redesigned `#console-panel` using CSS Flexbox: `display: flex; flex-direction: column;` with `#console-titlebar` (`height: 22px; flex-shrink: 0;`), `#console-output` (`flex-grow: 1; overflow-y: auto; overflow-x: hidden;`), and `#console-input-row` (`height: 26px; flex-shrink: 0;`).
    2. Explicitly styled `scrollbarvertical { width: 10px; }` with sleek tactical dark sliders (`#2b2b2b`).
    3. Replaced `word-break: break-all;` with `word-break: normal;` and wrapped plain text into text nodes via `CreateTextNode()` to prevent XML parsing issues with `<` and `>`.
- **Problem 2 (Command Execution Freezing the Engine Indefinitely)**:
  - Typing commands such as `help` or `cvarlist` caused the application to freeze permanently.
  - **Root Cause**:
    1. `CVarRegistry::ExecuteCommand` locked `m_mutex` (`std::mutex`) and invoked command callbacks while holding the lock.
    2. The `help` command callback called `ForEachCVar`, which attempted to acquire `m_mutex` on the same thread, causing an immediate re-entrant deadlock.
    3. The `cvarlist` command called `ExecuteCommand("help")`, recursively attempting to lock `m_mutex`.
  - **Fix**:
    1. Upgraded `m_mutex` from `std::mutex` to `std::recursive_mutex` in `src/core/ConsoleVariables.hpp`.
    2. Extracted the command callback under lock and executed it outside the mutex in `CVarRegistry::ExecuteCommand`.
- **Problem 3 (Use-After-Free Crash in `Rml::Context::UnloadDocument` during Shutdown)**:
  - Exiting the game produced an access violation `0xC0000005` at `RIP = 0x00007FF78713E900` in `std::vector<std::unique_ptr<Rml::Element>>::size()` inside `Rml::Context::UnloadDocument`.
  - **Root Cause**:
    1. Destruction order inversion in `ClientApp::Shutdown()`: `Rml::RemoveContext()` and `Rml::Shutdown()` were called before `m_consoleOverlay.Shutdown()`.
    2. When `m_consoleOverlay.Shutdown()` subsequently executed `m_document->Close()`, the parent `Rml::Context` had already been deallocated, resulting in a use-after-free on `ElementDocument*`.
    3. Furthermore, duplicate RmlUi shutdown blocks existed in `ClientApp::Shutdown()`.
  - **Fix**:
    1. Restructured `ClientApp::Shutdown()` so all RmlUi documents (`m_consoleOverlay.Shutdown()` and `m_telemetryHUD.Shutdown()`) are cleanly closed first while the RmlUi context is alive and valid.
    2. Context removal (`Rml::RemoveContext`) and `Rml::Shutdown()` are executed strictly after all document overlays are closed.
    3. Removed all duplicate shutdown invocations.

### 2.33 Elimination of Arbitrary Map Rescaling & Transition to Standard SI Metric Units (1 Unit = 1 Meter)
- **Problem**:
  - glTF 2.0 maps (e.g. `testMap.glb`, `industrialZone.glb`, and user custom maps) are authored in standard SI units where $1.0 = 1\text{ meter}$.
  - However, the simulation and movement engine was originally authored in legacy Source/Hammer units where the player was `72.0f` units tall (`KinematicConfig::STAND_HEIGHT`).
  - Without map scaling, the player was interpreted as **72 meters tall** (a 24-story skyscraper monster), making buildings (3m high) look like miniature dollhouses and doorways (2.1m) appear below the player's knees.
  - Previous workarounds applied arbitrary and hardcoded multiplier hacks directly to map vertices on import (`120.0f` for `testMap`, `23.0f` for `industrialZone`), distorting real-world proportions and breaking new map imports.
- **Root Cause**:
  - Unit mismatch between the asset pipeline (glTF standard meters) and the physics/kinematic constants (Source engine Hammer units).
- **Fix**:
  1. **Standardized Engine World Units to 1 unit = 1.0 meter (SI Metric)**:
     - **Player Dimensions**: `STAND_HEIGHT = 1.80f` (1.80m tall), `STAND_HALF_H = 0.90f`, `CROUCH_HALF_H = 0.675f` (1.35m crouch), `CAPSULE_RADIUS = 0.35f` (0.70m shoulder span).
     - **Kinematics & Tuning**: `MAX_STEP_SIZE = 0.35f` (35cm stairs/curb step-up), `SKIN_OFFSET = 0.002f` (2mm precision margin), ground probe delta `-0.05f` (5cm ground adhesion probe).
     - **Movement Speeds**: `MAX_RUN_SPEED = 6.50f` m/s (~23.4 km/h sprint), `MAX_WALK_SPEED = 3.50f` m/s (~12.6 km/h walk), `MAX_CROUCH_SPEED = 2.10f` m/s (~7.6 km/h stealth), `STOP_SPEED = 2.50f` m/s (counter-strafe friction threshold).
     - **Jump & Gravity**: `JUMP_IMPULSE = 4.60f` m/s (~1.08m jump apex), `GRAVITY = 15.0f` m/s² (crisp tactical FPS gravity curve).
     - **Camera & Eye Elevation**: Camera eye smoothly glides between `0.70m` above center (standing eye at 1.60m world height) and `0.45m` above center (crouching eye at 1.125m world height). Near plane `zNear = 0.05f` (5cm), far plane `zFar = 1000.0f` (1 km).
     - **Weapons & Combat**: Hitscan raycast `rangeUnits = 300.0f` meters. Head hitbox sphere radius `0.20m` (20cm), torso radius `0.35m` (35cm). Weapon deadzone speed `2.15f` m/s (33% of max speed).
  2. **100% Native 1:1 glTF Map Loading (Zero Map Rescaling)**:
  - **CVars for Control**:
     - `r_map_scale` (default `1.0` = native 1:1 glTF meter scale).
     - `r_map_name` (default `""` = auto-load all maps in `assets/maps/`).

---

### 2.34 Metric Kinematic Standardization, View Aim Punch, Visible Muzzle Tracers & PCG Uniform Disc Spread
- **Context & Motivation**:
  - Following the standardization of player kinematic movement to real-world meters per second ($v_{\max} = 6.5\text{ m/s}$), all kinematic, collision, and weapon trace values were calibrated to strict SI metric standards.
  - Furthermore, three critical gunplay feel issues were addressed:
    1. **Aim Punch (View Kick) was absent**: Bullets drifted up and sideways according to recoil patterns, but the camera/crosshair remained static on-screen, making recoil compensation intuitive and unreadable.
    2. **Tracers spawned at eye level**: Debug hitscan rays spawned from `fireOrigin` directly along the player's view vector, collapsing into single sub-pixel dots on screen.
    3. **Ring-only spread dispersion**: Golden-angle perimeter distribution concentrated bullet dispersion onto the outer perimeter rather than a uniform 2D disc.
- **Metric Consistency Checklist Implemented**:
  - `MAX_RUN_SPEED = 6.50f` m/s (~23.4 km/h running speed).
  - `STOP_SPEED = 2.50f` m/s (counter-strafe friction threshold, ~38% of max run speed).
  - `DEADZONE_SPEED = 2.15f` m/s (33% speed deadzone threshold where spread drops to pinpoint static accuracy).
  - `JUMP_IMPULSE = 4.80f` m/s (produces ~1.15m jump apex).
  - `GRAVITY = 12.0f` m/s² (snappy tactical FPS downward acceleration).
  - `MAX_STEP_SIZE = 0.45f` m (45 cm stairs/curb clearance).
  - `SKIN_OFFSET = 0.005f` m (5 mm precision floor prevents Jolt plane snagging and jitter).
  - `rangeUnits = 250.0f` m (max hitscan distance across `WeaponDef`, `CreateRifleDef`, `CreateDesertEagleDef`, and `ClientApp.cpp`).
  - `eyeOffsetZ = 0.70f` m (1.60m standing eye level, 1.125m crouch eye level relative to ground).
- **Camera Aim Punch Implementation**:
  - Added `Vec2 aimPunchDeltaDeg{0.0f, 0.0f};` to standard-layout POD `simulation::FireResult`.
  - In `WeaponSystem.cpp` (`StepWeapon`), calculated aim punch as a portion of the recoil pattern for each fired shot:
    ```cpp
    result.aimPunchDeltaDeg.x = currentPattern.pitchOffset * 0.55f; // Screen kicks up
    result.aimPunchDeltaDeg.y = currentPattern.yawOffset * 0.55f;   // Screen kicks laterally
    ```
  - Updated `WeaponFeedback::PredictTick` to return `simulation::FireResult`.
  - In `ClientApp.cpp`, applied `fireRes.aimPunchDeltaDeg` directly to `m_cameraPitch` and `m_cameraYaw` (clamped to $[-89^\circ, 89^\circ]$) and synchronized to `m_currentState.viewAngles`.
- **Visible Muzzle Tracer Origin**:
  - In `src/client/WeaponFeedback.cpp`, stopped spawning rays from camera center.
  - Computed barrel tip position using the camera's orthonormal basis vectors:
    ```cpp
    const simulation::Vec3 muzzleOrigin = fireResult.fireOrigin + (camRight * 0.18f) + (camDown * 0.12f) + (camForward * 0.35f);
    m_debugLinePass->AddHitscanRay(muzzleOrigin, rayEnd, 0.12f, renderer::DebugColors::Cyan);
    ```
  - This ensures tracers visibly streak across the viewport from the right-hand viewmodel toward the impact target.
- **Uniform 2D Disc Spread via PCG Hash**:
  - In `src/simulation/WeaponSystem.cpp`, replaced the golden-angle perimeter formula with a stateless 2D disc distribution using PCG hash:
    ```cpp
    float r = std::sqrt(RandomFloat(seed)) * inaccuracy;
    float theta = RandomFloat(seed) * 6.2831853f;
    spreadX = r * std::cos(theta);
    spreadY = r * std::sin(theta);
    ```
  - Initial shots cluster closer to the reticle center while respecting true weapon inaccuracy.
  - Guaranteed zero heap allocations, `noexcept`, standard layout POD types, and C++20 compliance.

---

### 2.35 Complete Rebuild: Decoupled Dual-System Weapon Architecture (System A Recoil + System B Spread Cone)
- **Problem**:
  - The previous weapon simulation used a single blended inaccuracy model where recoil and spread were fused together internally.
  - Recoil was computed internally only to bend the hitscan ray without ever writing back to `PlayerStateHot.recoilPitch` and `recoilYaw`.
  - Firing caused bullets to climb while camera and crosshairs remained completely static, destroying recoil feel, compensation, and visual feedback.
  - `wasAttackHeldLastTick` was tracked externally by callers, posing synchronization and edge-detection bug risks.
- **New Core Architecture**:
  - **SYSTEM A — Deterministic Recoil Pattern (Learnable & Visible)**:
    - Driven by per-shot tables (`const RecoilShot* recoilTable`) with pitch and yaw deltas per shot.
    - Yields `recoilPitchDelta` and `recoilYawDelta` in `FireResult` for each fired shot.
    - Caller accumulates these directly into `PlayerStateHot.recoilPitch` and `recoilYaw`.
    - Every tick, `ApplyRecoilRecovery(player, def, dt)` exponentially decays camera recoil back to center (`12.0f-16.0f` rate).
    - Camera and viewmodel rendering combine `(mouse-driven viewAngles) + (interpolated recoilPitch, recoilYaw)`, keeping raw `viewAngles` purely mouse-driven while crosshair and viewport kick naturally.
    - `ViewModelRenderer::ApplyRecoilKick` consumes `recoilPitchDelta` and `recoilYawDelta` directly, synchronizing gun kick to camera punch.
  - **SYSTEM B — Randomized Spread Cone (Invisible Landing Point)**:
    - Governed by movement state: `standStillSpreadDeg`, `walkSpreadDeg`, `runSpreadDeg`, and `airborneSpreadDeg`.
    - Seeded deterministically using PCG-XSH-RR hash based on `fireTick` and `shotsFiredThisBurst`, ensuring identical low-discrepancy 2D disc dispersion on client prediction and server authority.
    - Combined with `player.viewAngles` to produce `finalFireDirection` for hitscan raycasts.
  - **Data Structures**:
    - `DamageBracket`: Distance falloff brackets (`maxRange`, `headDamage`, `bodyDamage`, `legDamage`).
    - `WeaponDef`: Static, data-driven POD configuration with up to 4 damage brackets.
    - `WeaponState`: Runtime state tracking `currentAmmoInMag`, `reserveAmmo`, `lastFireTick`, `reloadStartTick`, `shotsFiredThisBurst`, `isReloading`, and internal `wasAttackHeldLastTick`.
    - `FireResult`: Separates `finalFireDirection` (System A + B) from `recoilPitchDelta` / `recoilYawDelta` (System A only).
    - `ResolveDamage(def, distance, zone)`: Helper mapping `HitZone` (`Head`, `Body`, `Legs`) across damage brackets.
    - Guaranteed zero heap allocations, standard-layout POD types, `noexcept`, and C++20 compliance.
- **Weapon Simulation Refinements (Predictive Precision & Spread Mechanics)**:
  - **`wasAttackHeldLastTick` Snapshotted Rollback Reconciliation**:
    - `wasAttackHeldLastTick` lives directly in `WeaponState` and is stored in `WeaponFeedback`'s 256-entry `stateHistory` ring buffer indexed by `cmd.sequenceNumber`.
    - `WeaponFeedback::Reconcile` checks the full `WeaponState` (including `wasAttackHeldLastTick`, `lastFireTick`, and `reloadStartTick`) and overwrites the entire historical slot and `localState` upon any divergence, guaranteeing client-side rollback replay accurately reproduces semi-auto trigger edge detection without bypassing reconciliation.
  - **Uniform-Disc Sampling with Square-Root Radial Scaling**:
    - Replaced golden-angle spiral sampling with true uniform-disc sampling:
      $$\theta = 2\pi \cdot \text{Hash1}(\text{fireTick}, \text{shotsFiredThisBurst})$$
      $$r = \text{spreadDeg} \cdot \sqrt{\text{Hash2}(\text{fireTick}, \text{shotsFiredThisBurst})}$$
    - Seeded by two independent deterministic pseudo-random integer hash functions (`Hash1` using MurmurHash3 finalizer and `Hash2` using PCG-XSH-RR mixing), guaranteeing natural disc density toward the center without clustering artifacts or wall-clock dependencies.
  - **Continuous Spread Tier Interpolation**:
    - Eliminated discrete tier snapping pops between standing, walking, and running:
      - Standing stillness: $v \le \text{speedThresholdStanding} \implies \text{standStillSpreadDeg}$
      - Walking transition: $t = \frac{v - v_{\text{stand}}}{v_{\text{walk}} - v_{\text{stand}}} \implies \text{lerp}(\text{standStillSpreadDeg}, \text{walkSpreadDeg}, t)$
      - Running transition: $t = \frac{v - v_{\text{walk}}}{v_{\text{run}} - v_{\text{walk}}} \implies \text{lerp}(\text{walkSpreadDeg}, \text{runSpreadDeg}, t)$
      - Airborne override: $\text{PlayerFlags::ON_GROUND} == 0 \implies \text{airborneSpreadDeg}$ directly (hard jump penalty preserved).
  - **Shot N Self-Recoil Kick in `finalFireDirection`**:
    - Bullet $N$ now leaves the barrel carrying shot $N$'s own kick:
      $$\text{effectivePitch} = \text{player.viewAngles.x} + \text{player.recoilPitch} + \text{result.recoilPitchDelta}$$
      $$\text{effectiveYaw} = \text{player.viewAngles.y} + \text{player.recoilYaw} + \text{result.recoilYawDelta}$$
    - Eliminates the 1-frame/1-shot lag between the visible camera crosshair punch and the actual trajectory of the bullet.
- **Infinite Ammo & Surface Bullet Holes (CS/Valorant Style Impact Decals)**:
  - **`cl_infinite_ammo`**: Registered CVar (default `true` for weapons testing). When enabled, magazine rounds are never depleted and reserve ammo stays perpetually replenished at 999,999. Can be toggled at any time in console via `cl_infinite_ammo 0/1`.
  - **Bullet Impact Decals (`AddBulletImpact`)**:
    - During local prediction in `WeaponFeedback.cpp`, bullets raycast against the physical level geometry (`CollisionWorld::Raycast`) along `fireResult.finalFireDirection`.
    - Upon striking any static collision surface (walls, obstacles, ground), a 5.0-second persistent bullet hole decal (`PersistentImpact`) is spawned.
    - `DebugLinePass::DrawBulletImpact` generates an 8-segment circle (35mm diameter) with internal crosshairs on the tangent plane of the hit surface and an outward normal depth indicator, pulled 2mm off the surface to eliminate Z-fighting.
    - Matches tactical FPS impact feedback seen in Counter-Strike and Valorant for immediate recoil spray pattern visualization and wall-tagging.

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
│   │   ├── ui/
│   │   │   └── TelemetryHUD.cpp / .hpp    # RmlUi DataModel "metrics" binding & 10 Hz throttle
│   │   └── renderer/
│   │       ├── VulkanContext.cpp / .hpp   # Vulkan 1.3 instance, devices, Immediate mode swapchain
│   │       ├── ForwardRenderer.cpp / .hpp # 4x MSAA render pass, double-buffered command recording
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
│   │   └── LagCompensator.cpp / .hpp      # Server-side historical entity rollback for lag-compensated hit registration
│   └── simulation/
│       ├── CollisionWorld.cpp / .hpp      # Jolt physics system, shape casting, ray casting
│       ├── PlayerController.cpp / .hpp    # Kinematic character controller, GoldSrc/Source-style movement
│       ├── WeaponSystem.cpp / .hpp        # Hitscan weapons, spread, recoil, and ammo management
│       ├── SimulationTypes.hpp            # Vector math, bounding volumes, and packed snapshot structs
│       └── MovementConfig.hpp             # Physics tickrate constants, player acceleration/speed
└── build-debug/
    └── bin/
        ├── client.exe                     # Client executable
        ├── server.exe                     # Dedicated server executable
        ├── assets/                        # Copied runtime fonts, UI templates, and console sheets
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

