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
3. [Shader Pipeline Setup & SPIR-V Generation](#3-shader-pipeline-setup--spir-v-generation)
4. [Step-by-Step Guide to Build and Run the Game](#4-step-by-step-guide-to-build-and-run-the-game)
5. [Directory Layout & File Reference](#5-directory-layout--file-reference)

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

---

## 4. Step-by-Step Guide to Build and Run the Game

Open PowerShell in `C:\Users\PC\Desktop\TacticalShooterGame`:

### Step 1: Compile All Shaders (Forward+ & RmlUi)
```powershell
glslc shaders/forward_opaque.vert -o shaders/forward_opaque.vert.spv
glslc shaders/forward_opaque.frag -o shaders/forward_opaque.frag.spv
glslc shaders/cluster_build.comp -o shaders/cluster_build.comp.spv
glslc shaders/cluster_cull.comp -o shaders/cluster_cull.comp.spv
glslc shaders/rmlui.vert -o shaders/rmlui.vert.spv
glslc shaders/rmlui.frag -o shaders/rmlui.frag.spv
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

**Terminal 2 (Client):**
```powershell
cd C:\Users\PC\Desktop\TacticalShooterGame\build-debug\bin
.\client.exe
```

*In-game controls:*
- **`ESC`**: Clean graceful shutdown (writes minidump if an unexpected crash occurs).
- **`F3`** (or **`F1`**): Toggle FPS limiter between **240 FPS** and **UNLIMITED**.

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
│   │   ├── RobotoMono-Regular.ttf         # Monospace font for telemetry HUD
│   │   └── RobotoMono-Bold.ttf            # Bold font variant
│   └── ui/
│       ├── perf_metrics.rml               # Tactical telemetry HUD document & data bindings
│       └── perf_metrics.rcss              # HUD style sheet (tactical dark theme, neon accents)
├── shaders/
│   ├── cluster_build.comp                 # Compute shader: generates view-space cluster AABBs
│   ├── cluster_cull.comp                  # Compute shader: culls lights into cluster grid
│   ├── forward_opaque.vert                # Vertex shader: clustered Forward+ geometry
│   ├── forward_opaque.frag                # Fragment shader: clustered Forward+ PBR evaluation
│   ├── rmlui.vert                         # Vertex shader: 2D orthographic UI projection
│   ├── rmlui.frag                         # Fragment shader: textured/colored UI elements
│   └── *.spv                              # Compiled SPIR-V binaries
├── src/
│   ├── client/
│   │   ├── main.cpp                       # Client entry point
│   │   ├── ClientApp.cpp / .hpp           # SDL3 loop, window events, 240 FPS limiter, F3 toggle
│   │   ├── InputManager.cpp / .hpp        # SDL3 mouse and keyboard polling
│   │   ├── NetworkClient.cpp / .hpp       # GNS connection handling, packet transmission
│   │   ├── PerformanceMetrics.cpp / .hpp  # Rolling frame metrics (FPS, 1% Lows, CPU/GPU, RTT)
│   │   ├── ui/
│   │   │   └── TelemetryHUD.cpp / .hpp    # RmlUi DataModel "metrics" binding & 10 Hz throttle
│   │   └── renderer/
│   │       ├── VulkanContext.cpp / .hpp   # Vulkan 1.3 instance, devices, Immediate mode swapchain
│   │       ├── ForwardRenderer.cpp / .hpp # 4x MSAA render pass, double-buffered command recording
│   │       ├── ClusteredLighting.cpp /.hpp# Descriptor layouts, compute dispatch, cluster buffers
│   │       ├── GpuProfiler.cpp / .hpp     # Double-buffered Vulkan timestamp query pool (64 slots)
│   │       ├── RmlUiRenderInterface.cpp/.hpp # Vulkan 1.3 2D rendering backend for RmlUi
│   │       └── VulkanDebug.cpp / .hpp     # Validation layers and GPU crash breadcrumbs
│   ├── core/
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
│   │   └── ServerMain.cpp                 # Dedicated server listener, 128 Hz tick loop
│   └── simulation/
│       ├── CollisionWorld.cpp / .hpp      # Jolt physics system, shape casting, ray casting
│       └── MovementConfig.hpp             # Physics tickrate constants, player acceleration/speed
└── build-debug/
    └── bin/
        ├── client.exe                     # Client executable
        ├── server.exe                     # Dedicated server executable
        ├── assets/                        # Copied runtime fonts and UI templates
        └── shaders/                       # Directory containing all .spv binaries for runtime
```
