# Networking & Performance Engineering

This document details the low-latency **128 Hz rollback netcode**, **lag compensation**, **zero-allocation memory architecture**, **4-tier multithreading**, and **frame-phase telemetry** implemented in the Tactical Shooter Engine.

---

## Table of Contents

- [1. Networking Architecture (128 Hz Authoritative Client-Server)](#1-networking-architecture-128-hz-authoritative-client-server)
  - [1.1 Transport Layer (Valve GameNetworkingSockets)](#11-transport-layer-valve-gamenetworkingsockets)
  - [1.2 Zero-Allocation Bitstream Serialization](#12-zero-allocation-bitstream-serialization)
  - [1.3 Redundant Input Packing (`CLIENT_INPUT`)](#13-redundant-input-packing-client_input)
  - [1.4 Client-Side Prediction & Rollback Reconciliation](#14-client-side-prediction--rollback-reconciliation)
  - [1.5 Bit-Exact State Verification & Desync Diagnostics](#15-bit-exact-state-verification--desync-diagnostics)
  - [1.6 Remote Entity Interpolation & Extrapolation](#16-remote-entity-interpolation--extrapolation)
  - [1.7 Server-Side Lag Compensation & Hitscan Validation](#17-server-side-lag-compensation--hitscan-validation)
  - [1.8 LAN Server Discovery (`LanBeacon` & `LanScanner`)](#18-lan-server-discovery-lanbeacon--lanscanner)
  - [1.9 Built-In Network Emulation & Telemetry](#19-built-in-network-emulation--telemetry)
- [2. Performance & Systems Engineering](#2-performance--systems-engineering)
  - [2.1 4-Tier Multithreading & Core Affinity](#21-4-tier-multithreading--core-affinity)
  - [2.2 Lock-Free Concurrency Primitives](#22-lock-free-concurrency-primitives)
  - [2.3 Zero-Allocation Hot Paths & Memory Management](#23-zero-allocation-hot-paths--memory-management)
  - [2.4 Lock-Free CVar Architecture](#24-lock-free-cvar-architecture)
  - [2.5 Frame-Phase Profiler & Telemetry (`PerformanceMetrics`)](#25-frame-phase-profiler--telemetry-performancemetrics)
  - [2.6 Compiler, ABI & SIMD Optimizations](#26-compiler-abi--simd-optimizations)

---

## 1. Networking Architecture (128 Hz Authoritative Client-Server)

Both the client prediction loop and the dedicated server (`ServerMain.cpp`) run on a **fixed 128 Hz monotonic tick** ($\Delta t = 7.8125\text{ ms}$).

### 1.1 Transport Layer (Valve GameNetworkingSockets)
- Built on **GameNetworkingSockets (GNS)** over UDP (`SteamNetworkingSockets`).
- Default game port: **`27015`** (`NetworkClient::Connect`).
- Gameplay packets are transmitted using **`UnreliableNoDelay`** to avoid head-of-line blocking and TCP/reliable-retransmission stalls.
- Windows builds link `BCrypt` for AES/SHA256 and Ed25519/Curve25519 crypto; Unix builds link `OpenSSL`.

### 1.2 Zero-Allocation Bitstream Serialization
Located in `src/core/BitStream.hpp`:
- `core::BitWriter` and `core::BitReader` operate directly over stack-allocated `uint8_t` buffers (e.g., `uint8_t payload[128]` in `NetworkClient::SendTickInput`) with **zero heap allocations**.
- Supports arbitrary LSB-first bit-level packing (`WriteBits` / `ReadBits` 0–32 bits), 1-bit booleans (`WriteFlag` / `ReadFlag`), and range-quantized floats (`WriteFloat` / `WriteSignedFloat`).
- Tracks overflow state without throwing exceptions (`HasOverflowed()`).

### 1.3 Redundant Input Packing (`CLIENT_INPUT`)
To survive UDP packet loss without stalling or waiting for retransmissions (`src/client/NetworkClient.cpp`):
- Every tick, `NetworkClient::SendTickInput` stores the current `simulation::UserCommand` in a 256-slot `core::RingBuffer` (`m_cmdHistory`).
- Each outbound `PacketType::CLIENT_INPUT` packet bundles **up to 3 commands in chronological ascending order**: `[N-2, N-1, N]` (the current command plus 2 redundant preceding commands).
- Each command serializes:
  - `sequenceNumber` (32-bit)
  - `clientTick` (32-bit)
  - `pitch` & `yaw` (32-bit `std::bit_cast<uint32_t>`)
  - `buttons` (8-bit bitmask)
  - `moveForward` / `moveRight`

### 1.4 Client-Side Prediction & Rollback Reconciliation
Implemented in `src/client/PredictionEngine.hpp` / `.cpp`:
- **256-Slot History Ring Buffer**: `PredictionEngine` maintains `core::RingBuffer<PredictionEntry, 256>` (~2.0 seconds of unacknowledged commands and predicted `PlayerStateHot` snapshots at 128 Hz).
- **Optimistic Prediction**: `PredictTick(cmd)` immediately advances local movement and weapon state on the client without waiting for the server.
- **Server Snapshot Reconciliation** (`OnServerSnapshotReceived`):
  1. Receives `PacketType::SERVER_SNAPSHOT` containing `lastAckSeq`, `serverTick`, authoritative `PlayerStateHot` (position, velocity, viewAngles, etc.), and `serverStateHash`.
  2. Compares the client's predicted position at `ackSequence` against `authoritativeState.position`.
  3. **Drift Tolerance**: If squared positional error exceeds `DRIFT_TOLERANCE_SQ` ($0.01^2$ units), the engine increments `m_mispredictionCount`, snaps state to the authoritative server snapshot, and **deterministically re-simulates** all pending unacknowledged commands from `ackSequence + 1` up to `m_latestSequence`.
- **Input Lead Telemetry**: `NetworkClient::GetInputLead()` tracks `m_lastSentSeq - m_lastAckSeq` (how many ticks ahead of the server the client is currently predicting), and records a 64-entry `TimelineEvent` ring buffer (`SentCmd`, `AckSnapshot`, `Misprediction` with `rollbackDepth`).

### 1.5 Bit-Exact State Verification & Desync Diagnostics
Implemented in `src/core/StateVerification.hpp`:
- **`HashPlayerState()`**: Header-only, zero-allocation **64-bit FNV-1a** state hasher (`0xcbf29ce484222325` basis, `0x100000001b3` prime).
- **Sub-Millimeter Float Normalization**: `NormalizeFloatBits()` standardizes `-0.0f` to `+0.0f` and quantizes floats at `10000.0f` ($0.1\text{ mm}$) to eliminate 1-ULP IEEE-754 drift across platforms/compilers.
- **Hashed Fields**: `position (x,y,z)`, `velocity (x,y,z)`, `viewAngles (pitch,yaw)`, `inaccuracy`, `recoilPitch`, `recoilYaw`, `flags`, `health`, `armor`, and `onGround`.
- **`TickVerificationPacket`**: Packed 12-byte struct (`tickNumber` + `stateHash`).
- **Guarded Desync Diff**: When `core::net_dumptick` is enabled, mismatches print a side-by-side binary/float ANSI-colored diff table without impacting normal runtime performance when disabled.

### 1.6 Remote Entity Interpolation & Extrapolation
Implemented in `src/client/RemoteEntityBuffer.hpp` / `.cpp`:
- **`RemoteEntityManager`**: Tracks up to `MAX_REMOTE_ENTITIES = 16` and `MAX_PENDING_SHOTS = 32`, advancing a continuous client-side estimated server clock (`m_estimatedServerTime`) across the render loop.
- **`RemoteEntityBuffer`**: Per-entity `core::RingBuffer<RemoteEntitySnapshot, 64>` (500 ms of history at 128 Hz).
- **Interpolation Delay**: Renders remote players at:
  $$T_{\text{render}} = T_{\text{server}} - 2 \times \Delta t_{\text{tick}} \quad (15.625\text{ ms})$$
  with shortest-path circular angle interpolation (`LerpAngle` / `ShortestAngleDelta`).
- **Clamped Extrapolation & Teleport Guard**: If snapshots arrive late, velocity extrapolation is clamped to `MAX_EXTRAPOLATION_TIME = 100 ms`; positional jumps exceeding `256.0` units (~6.4 m) snap instead of interpolating.

### 1.7 Server-Side Lag Compensation & Hitscan Validation
Implemented in `src/server/LagCompensator.hpp` / `.cpp` and `src/server/HitscanResolver.hpp` / `.cpp`:
- **128-Tick Rewind History**: `LagCompensator` stores `HISTORY_CAPACITY = 128` snapshots (exactly 1.0 second at 128 Hz) for up to `MAX_TRACKED_PLAYERS = 128` (clients `0–15` and bots `100–103`).
- **Hitbox Rewind & Interpolation**: On weapon fire (`ValidateHit`), the server verifies `clientFiredTick` is within the 128-tick window, rewinds and interpolates the target's 4-bone `HitboxSet` OBBs (Head, Torso, Arms, Legs) between surrounding snapshots, runs tests, and restores active hitboxes immediately.
- **Intersection Primitives**:
  - `IntersectRayOBB`: Slab-based Ray-OBB intersection.
  - `IntersectRayTriangle`: Möller–Trumbore Ray-Triangle intersection against `core::CharacterMeshSet` for exact per-triangle hitscan validation.

### 1.8 LAN Server Discovery (`LanBeacon` & `LanScanner`)
Implemented in `src/core/LanDiscovery.hpp` / `.cpp`:
- Zero-dependency non-blocking UDP broadcast discovery on port **`27014`** (`LAN_DISCOVERY_PORT`).
- `LanScanner` broadcasts a `LanQueryPacket` (`'TACQ'`) to `255.255.255.255:27014` with `clientTimestampMs`.
- `LanBeacon` on the dedicated server replies with a packed `LanResponsePacket` (`'TACR'`) containing `gamePort` (`27015`), `activePlayers`, `maxPlayers`, `tickRate` (`128`), `serverName`, `mapName`, and echoed timestamp for LAN RTT calculation.

### 1.9 Built-In Network Emulation & Telemetry
- **Global GNS Emulation** (`NetworkClient.cpp`):
  - `net_fakeping` (`0–1000 ms`): Split symmetrically into `FakePacketLag_Send = fakePing * 0.5f` and `FakePacketLag_Recv = fakePing * 0.5f` via `ISteamNetworkingUtils`.
  - `net_fakeloss` (`0–100%`): Applied to `FakePacketLoss_Send` and `FakePacketLoss_Recv`.
- **Real-Time Network Health** (`NetworkHealthMetrics` in `PerformanceMetrics.hpp`):
  - Queries GNS `SteamNetConnectionRealTimeStatus_t` for `pingMs`, `pingMinMs`/`pingAvgMs`/`pingMaxMs` (~6 s window), `packetLossInPct`, `packetLossOutPct`, `jitterMs` (ping stdDev), `bandwidthInKbps`, `bandwidthOutKbps`, `pendingUnreliableBytes`, `tickDelta`, `rollbacksLastSec`, and `lastDesyncDistance`.

---

## 2. Performance & Systems Engineering

### 2.1 4-Tier Multithreading & Core Affinity
The engine isolates latency-sensitive loops onto dedicated hardware threads:

| Core | Thread | Responsibilities |
| :--- | :--- | :--- |
| **Core 0** | Main & Render | `SDL3` event polling, `NetworkClient`, `bgfx` rendering, `RmlUi` UI & HUD |
| **Core 1** | Simulation Worker | Dedicated 128 Hz `SimulationThread` (`src/simulation/SimulationThread.hpp`) |
| **Core 2** | Audio Mixer | Real-time `miniaudio` mixer (`THREAD_PRIORITY_TIME_CRITICAL`, 128-voice pool) |
| **Core 3..N** | Job System | Lock-free work-stealing `JobSystem` (`src/core/JobSystem.hpp`) for parallel glTF loading & physics |

**Zero-Lock Simulation-to-Render Handoff** (`SimulationThread.hpp`):
- Core 0 pushes `UserCommand`s to Core 1 via a lock-free SPSC queue (`INPUT_QUEUE_CAPACITY = 256`).
- Core 1 writes to a **double-buffered, cacheline-aligned (`alignas(64)`) `RenderStateSnapshot`** (`m_snapshots[2]`) and flips `m_activeSnapshotIndex` with `memory_order_release`/`acquire` so Core 0 performs wait-free reads.

### 2.2 Lock-Free Concurrency Primitives
- **`core::JobSystem`** (`src/core/JobSystem.hpp`):
  - Cacheline-aligned (`alignas(64)`) `Job` struct (`sizeof(Job) == 64` bytes) with a 40-byte inline payload to avoid heap indirection.
  - `JobHandle` uses `(index, generation)` pairs to prevent ABA recycling bugs.
  - `LockFreeMPSCQueue<WorkerResult, 1024>`: Cacheline-padded (`alignas(64)`) bounded MPSC queue with per-slot atomic sequence counters for worker-to-render-thread handoffs (`TextureDecoded`, `MeshParsed`, `AudioDecoded`).
- **`SpscCommandQueue`** (`src/client/audio/AudioTypes.hpp` & `SimulationThread.hpp`):
  - Wait-free single-producer/single-consumer ring queues for Core 0 → Core 1 (`UserCommand`, 256 slots) and Simulation → Audio (`AudioCommand`, 512 slots).
- **Non-Blocking Server Stdin** (`ServerConsoleInput.cpp`):
  - Runs `std::getline` on a dedicated background thread and swaps completed lines into the server tick loop once per tick via `std::swap`, preventing console I/O from stalling the 128 Hz tick.

### 2.3 Zero-Allocation Hot Paths & Memory Management
Runtime heap allocations (`new`, `malloc`, `std::vector` growth, dynamic `std::string`) are prohibited inside `Render`, `ProcessInput`, and `UpdateSimulation`.
- **`core::RingBuffer<T, N>`** (`src/core/RingBuffer.hpp`):
  - Compile-time power-of-two capacity (`(N & (N - 1)) == 0`) with bitmask indexing (`index & (N - 1)`), requiring `std::is_standard_layout_v<T>`.
- **`core::ArenaAllocator`** (`src/core/ArenaAllocator.hpp`):
  - Virtual-memory-backed linear bump allocator (`VirtualAlloc` on Windows, `mmap` on Unix) defaulting to **4 MB** (`DEFAULT_CAPACITY`), page-aligned with O(1) `Reset()`.
- **Immediate Debug Lines**: `BgfxRenderer::PushLine()` enqueues 3D debug lines into pre-allocated frame buffers with zero per-frame heap allocations.

### 2.4 Lock-Free CVar Architecture
Implemented in `src/core/ConsoleVariables.hpp` / `.cpp`:
- **Case-Insensitive FNV-1a Hashing**: `HashCVarName()` computes 32-bit FNV-1a hashes at `constexpr` compile time.
- **Zero-Mutex Reads**:
  - `GetBool()`, `GetInt()`, `GetFloat()` use `std::atomic::load(std::memory_order_relaxed)`.
  - String CVars use **double-buffered `m_stringBuffers[2]`** with an atomic `m_activeStringIdx` (`memory_order_acquire`) for lock-free, allocation-free `GetStringView()` on 128 Hz hot paths.
- Supports `CVAR_CHEAT`, `CVAR_ARCHIVE`, and `CVAR_REPLICATED` (`ReplicatedCvarChange`).

### 2.5 Frame-Phase Profiler & Telemetry (`PerformanceMetrics`)
Implemented in `src/client/PerformanceMetrics.hpp` / `.cpp` and displayed at 10 Hz by `TelemetryHUD` (`perf_metrics.rml`):
- **Hierarchical Exclusive Phase Accounting** (`CpuPhase`):
  Every millisecond of the main loop is attributed to one exclusive phase (nested scopes subtract from their parent) so `sum(phases) + Unaccounted == wallClockFrameTime`:
  - **Work**: `Input`, `Network`, `Simulation`, `HudLogic`, `UiLayout`, `RenderRecord`, `SceneDraw`, `ViewModel`, `UiRender`, `Resize`, `Telemetry`.
  - **Wait**: `GpuSync` (`bgfx::frame()`).
  - **Idle**: `Limiter` (frame-rate cap sleep/spin).
- **Drift-Free Rolling Percentiles** (`RollingWindow<N>`):
  - Computes `avg`, `min`, `max`, `stdDev`, `p50`, `p95`, and `p99` on demand using `std::nth_element` on a stack copy (never a running sum, eliminating floating-point drift).
  - Derives **1% Low FPS** from `1000.0f / frameTimeP99Ms`.
- **Automatic Bottleneck Classification** (`Bottleneck`):
  - `FrameLimited`: Limiter sleeps >10% of frame time.
  - `GpuBound`: `bgfxWaitSubmitMs` / `GpuSync` dominates.
  - `CpuBound`: CPU work phases dominate.
- **Spike & Sim-Thread Diagnostics**:
  - Tracks `hitchCount` (frames > 2x smoothed frame time), `lastHitchMs`, and `lastHitchPhase`.
  - Measures `SimulationThread` tick work (`simThreadTickUs`, `simThreadTickMaxUs`), scheduling lateness (`simThreadLateMaxUs`), and deadline overruns (`simThreadOverrunsLastSec`).
- **bgfx Backend Cross-Check**: Captures `bgfx::Stats` (`cpuTimeMs`, `gpuTimeMs`, `waitRenderMs`, `waitSubmitMs`, `maxGpuLatencyFrames`, draw/compute/blit counts).

### 2.6 Compiler, ABI & SIMD Optimizations
Configured in `CMakeLists.txt`:
- **Strict `-Werror` Policy**: First-party targets compile with `-Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Werror` (or `/W4 /WX` on MSVC).
- **Release Optimization**: `-O3 -ffast-math` (GCC/Clang) or `/O2 /Oi /Ot /Oy /fp:fast /GL /LTCG` (MSVC), with Ninja parallel builds.
- **MinGW-w64 x64 ABI Stack Alignment Guard**: GCC on 64-bit Windows (PR target/54412) cannot guarantee 32-byte stack alignment for AVX across 16-byte Windows x64 ABI boundaries. `CMakeLists.txt` enforces `-mstackrealign`, `-mno-avx`, `-mno-avx2`, `USE_AVX=OFF`, `USE_AVX2=OFF`, and `USE_SSE4_2=ON` / `USE_SSE4_1=ON` for JoltPhysics and engine code.
