cmake_minimum_required(VERSION 3.24)

project(TacticalShooter
    VERSION 0.1.0
    LANGUAGES C CXX
)

# -----------------------------------------------------------------------------
# C++20 Standard Configuration
# -----------------------------------------------------------------------------
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Default to Release mode if unspecified
if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE "Release" CACHE STRING "Build type (Debug, Release, RelWithDebInfo)" FORCE)
endif()

# Output directories
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/lib)

# -----------------------------------------------------------------------------
# MSYS2 MinGW64 dependency prefix (auto-locates Protobuf, Abseil, etc.)
# -----------------------------------------------------------------------------
if(WIN32)
    list(APPEND CMAKE_PREFIX_PATH "C:/msys64/mingw64")
    set(CMAKE_PREFIX_PATH "${CMAKE_PREFIX_PATH}" CACHE STRING "" FORCE)
endif()

# -----------------------------------------------------------------------------
# Ninja & Parallel Build Acceleration
# -----------------------------------------------------------------------------
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_GENERATOR MATCHES "Ninja")
    message(STATUS "[Build System] Configured with Ninja generator for ultra-fast parallel builds.")
    if(MSVC)
        # /FS: Forces synchronous PDB writes to allow parallel cl.exe processes under Ninja
        add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:/FS>)
    elseif(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
        add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-fcolor-diagnostics>)
    elseif(CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        add_compile_options($<$<COMPILE_LANGUAGE:C,CXX>:-fdiagnostics-color=always>)
    endif()
else()
    message(STATUS "[Build System] Tip: Use '-G Ninja' or CMake Presets for maximum parallel compilation speed.")
endif()

# -----------------------------------------------------------------------------
# Compiler Flags: Warnings as Errors, Fast-Math, and Aggressive Optimizations
# Applied strictly to first-party targets (isolated from extern/ submodules)
# -----------------------------------------------------------------------------
add_library(project_warnings_and_optimizations INTERFACE)

target_compile_features(project_warnings_and_optimizations INTERFACE cxx_std_20)

if(MSVC)
    target_compile_options(project_warnings_and_optimizations INTERFACE
        /W4
        /WX                 # Treat warnings as errors
        /permissive-        # Strict standard conformance
        /Zc:inline          # Remove unreferenced functions/data
        $<$<CONFIG:Release,RelWithDebInfo>:
            /O2             # Maximum optimization (favor speed)
            /Oi             # Generate intrinsic functions
            /Ot             # Favor fast code
            /Oy             # Omit frame pointer
            /fp:fast        # Fast floating-point model
            /GL             # Whole program optimization
        >
    )
    target_link_options(project_warnings_and_optimizations INTERFACE
        $<$<CONFIG:Release,RelWithDebInfo>:
            /LTCG           # Link-time code generation
            /OPT:REF
            /OPT:ICF
        >
    )
    target_compile_definitions(project_warnings_and_optimizations INTERFACE
        _CRT_SECURE_NO_WARNINGS
        NOMINMAX
        WIN32_LEAN_AND_MEAN
    )
else()
    # GCC and Clang
    target_compile_options(project_warnings_and_optimizations INTERFACE
        -Wall
        -Wextra
        -Wpedantic
        -Werror             # Treat warnings as errors
        -Wshadow
        -Wnon-virtual-dtor
        -Wcast-align
        -Wunused
        -Woverloaded-virtual
        -Wconversion
        -Wsign-conversion
        -g
        -mstackrealign      # Realign stack for SIMD on Windows x64 ABI
        $<$<PLATFORM_ID:Windows>:-mno-avx>
        $<$<PLATFORM_ID:Windows>:-mno-avx2>
        $<$<CONFIG:Release,RelWithDebInfo>:
            -O3             # Aggressive optimizations
            -ffast-math     # Fast math execution
            -fno-omit-frame-pointer
        >
    )
    if(NOT APPLE AND NOT WIN32)
        target_link_options(project_warnings_and_optimizations INTERFACE
            $<$<CONFIG:Release,RelWithDebInfo>:
                -Wl,-O1
                -Wl,--as-needed
            >
        )
    endif()

    # Statically link the MinGW/GCC runtime on Windows so client.exe/server.exe
    # do not depend on libstdc++-6.dll, libgcc_s_seh-1.dll, or
    # libwinpthread-1.dll being present/on PATH at runtime.
    if(WIN32 AND CMAKE_CXX_COMPILER_ID STREQUAL "GNU")
        target_link_options(project_warnings_and_optimizations INTERFACE
            -static-libgcc
            -static-libstdc++
            -static -lwinpthread
            -Wl,--export-all-symbols
        )
    endif()
endif()

# -----------------------------------------------------------------------------
# System & Graphics Dependencies
# -----------------------------------------------------------------------------
find_package(Vulkan REQUIRED)
find_package(Threads REQUIRED)

# -----------------------------------------------------------------------------
# Submodules in extern/ (Third-party)
# -----------------------------------------------------------------------------
# 1. SDL3 Configuration
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_SHARED ON CACHE BOOL "" FORCE)
set(SDL_STATIC OFF CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/SDL3/CMakeLists.txt")
    add_subdirectory(extern/SDL3 EXCLUDE_FROM_ALL)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/SDL/CMakeLists.txt")
    add_subdirectory(extern/SDL EXCLUDE_FROM_ALL)
endif()

# 2. Volk Configuration
set(VOLK_INSTALL OFF CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/volk/CMakeLists.txt")
    add_subdirectory(extern/volk EXCLUDE_FROM_ALL)
endif()

# 3. VulkanMemoryAllocator (VMA) Configuration
set(VMA_BUILD_SAMPLES OFF CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/VMA/CMakeLists.txt")
    add_subdirectory(extern/VMA EXCLUDE_FROM_ALL)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/VulkanMemoryAllocator/CMakeLists.txt")
    add_subdirectory(extern/VulkanMemoryAllocator EXCLUDE_FROM_ALL)
endif()

# 4. Jolt Physics Configuration
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)

# Workaround for GCC PR target/54412 on 64-bit Windows:
# GCC cannot reliably maintain 32-byte stack alignment with -mavx/-mavx2 under the 16-byte
# Windows x64 ABI, causing 0xC0000005 crashes on vmovdqa in std::format.
# Switching Jolt to SSE4.2 uses 128-bit XMM registers (16-byte alignment), matching Windows natively.
if(WIN32 AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set(USE_AVX512 OFF CACHE BOOL "" FORCE)
    set(USE_AVX2 OFF CACHE BOOL "" FORCE)
    set(USE_AVX OFF CACHE BOOL "" FORCE)
    set(USE_F16C OFF CACHE BOOL "" FORCE)
    set(USE_FMADD OFF CACHE BOOL "" FORCE)
    set(USE_SSE4_2 ON CACHE BOOL "" FORCE)
    set(USE_SSE4_1 ON CACHE BOOL "" FORCE)
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/JoltPhysics/Build/CMakeLists.txt")
    add_subdirectory(extern/JoltPhysics/Build EXCLUDE_FROM_ALL)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/JoltPhysics/CMakeLists.txt")
    add_subdirectory(extern/JoltPhysics EXCLUDE_FROM_ALL)
endif()

# 5. GameNetworkingSockets Configuration
# Uses MSYS2's system Protobuf (shared) via CMAKE_PREFIX_PATH above.
# libprotobuf.dll must be reachable at runtime via PATH
# (C:\msys64\mingw64\bin) or copied next to the built executables.
# Avoid OpenSSL requirement on Windows by using native BCrypt instead.
if(WIN32)
    set(USE_CRYPTO "BCrypt" CACHE STRING "Crypto library for AES/SHA256" FORCE)
    set(USE_CRYPTO25519 "BCrypt" CACHE STRING "Crypto library for Ed25519/Curve25519" FORCE)
else()
    set(USE_CRYPTO "OpenSSL" CACHE STRING "Crypto library for AES/SHA256" FORCE)
    set(USE_CRYPTO25519 "OpenSSL" CACHE STRING "Crypto library for Ed25519/Curve25519" FORCE)
endif()

set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/GameNetworkingSockets/CMakeLists.txt")
    add_subdirectory(extern/GameNetworkingSockets EXCLUDE_FROM_ALL)
endif()
# 6. RmlUi Configuration for UI
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(RMLUI_SAMPLES OFF CACHE BOOL "" FORCE)
set(RMLUI_TESTS OFF CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/RmlUi/CMakeLists.txt")
    add_subdirectory(extern/RmlUi EXCLUDE_FROM_ALL)
endif()

# -----------------------------------------------------------------------------
# Target 1: libsimulation (Deterministic Static Simulation Library)
# -----------------------------------------------------------------------------
# Pure simulation library: zero rendering, zero windowing, zero direct sockets
add_library(simulation STATIC
    src/core/CrashHandler.cpp
    src/core/Logger.cpp
    src/core/ConsoleVariables.cpp
    src/simulation/PlayerController.cpp
    src/simulation/WeaponSystem.cpp
    src/simulation/CollisionWorld.cpp
)
add_library(libsimulation ALIAS simulation)

target_include_directories(simulation
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
    SYSTEM PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/JoltPhysics
        ${CMAKE_CURRENT_SOURCE_DIR}/extern
)

target_link_libraries(simulation
    PUBLIC
        project_warnings_and_optimizations
        Jolt
        Threads::Threads
)

if(WIN32)
    target_link_libraries(simulation PUBLIC dbghelp)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(
        src/core/CrashHandler.cpp
        PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-sign-conversion;-Wno-pedantic"
    )
    set_source_files_properties(src/simulation/CollisionWorld.cpp PROPERTIES
        COMPILE_OPTIONS "-Wno-conversion;-Wno-sign-conversion"
    )
endif()

# -----------------------------------------------------------------------------
# Target 2: server (Headless Dedicated Server Executable)
# -----------------------------------------------------------------------------
add_executable(server
    src/server/ServerMain.cpp
    src/server/LagCompensator.cpp
    src/server/HitscanResolver.cpp
    src/server/ServerConsoleInput.cpp
    src/server/BotController.cpp
    src/core/EntityRegistry.cpp
    src/core/GltfImporter.cpp
    src/core/MapLoader.cpp
)

target_compile_definitions(server PRIVATE HEADLESS_SERVER=1)

target_include_directories(server
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/server
    SYSTEM PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/GameNetworkingSockets/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/cgltf
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/SDL3/include
)

target_link_libraries(server
    PRIVATE
        simulation
        project_warnings_and_optimizations
        SDL3::SDL3
        GameNetworkingSockets
        Threads::Threads
)

if(WIN32)
    target_link_libraries(server PRIVATE ws2_32)
endif()

# -----------------------------------------------------------------------------
# Target 3: client (Graphics Client Executable)
# -----------------------------------------------------------------------------
add_executable(client
    src/client/main.cpp
    src/client/ClientApp.cpp
    src/client/NetworkClient.cpp
    src/client/InputManager.cpp
    src/client/PredictionEngine.cpp
    src/client/WeaponFeedback.cpp
    src/client/RemoteEntityBuffer.cpp
    src/client/PerformanceMetrics.cpp
    src/client/ui/TelemetryHUD.cpp
    src/client/ClientConsoleOverlay.cpp
    src/client/MenuSystem.cpp
    src/client/HudOverlay.cpp
    src/client/renderer/VulkanContext.cpp
    src/client/renderer/VulkanDebug.cpp
    src/client/renderer/GpuProfiler.cpp
    src/client/renderer/RenderPassForward.cpp
    src/client/renderer/ClusteredLighting.cpp
    src/client/renderer/MeshBuffer.cpp
    src/client/renderer/VulkanTextureUpload.cpp
    src/client/renderer/ForwardRenderer.cpp
    src/client/renderer/ViewModelRenderer.cpp
    src/client/renderer/DebugLinePass.cpp
    src/client/renderer/RmlUiRenderInterface.cpp
    src/core/ResourceManager.cpp
    src/core/EntityRegistry.cpp
    src/core/GltfImporter.cpp
    src/core/MapLoader.cpp
)

target_include_directories(client
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/client
        ${Vulkan_INCLUDE_DIRS}
    SYSTEM PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/extern
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/VMA/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/GameNetworkingSockets/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/SDL3/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/volk
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/RmlUi/Include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/cgltf
)

target_link_libraries(client
    PRIVATE
        simulation
        project_warnings_and_optimizations
        SDL3::SDL3
        volk
        VulkanMemoryAllocator
        GameNetworkingSockets
        Vulkan::Vulkan
        Threads::Threads
)

if(TARGET rmlui_core)
    target_link_libraries(client PRIVATE rmlui_core)
elseif(TARGET rmlui)
    target_link_libraries(client PRIVATE rmlui)
endif()
target_compile_definitions(client PRIVATE RMLUI_STATIC_LIB)

if(WIN32)
    target_link_libraries(client PRIVATE ws2_32)
endif()

# Compile Shaders to SPIR-V if glslc or glslangValidator is available
find_program(GLSLC_EXECUTABLE NAMES glslc glslangValidator HINTS $ENV{VULKAN_SDK}/bin C:/VulkanSDK/*/bin C:/msys64/mingw64/bin C:/mingw64/bin)
if(GLSLC_EXECUTABLE)
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.vert.spv
        COMMAND ${GLSLC_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.vert -o ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.vert.spv
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.vert
        COMMENT "Compiling rmlui.vert to SPIR-V..."
    )
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.frag.spv
        COMMAND ${GLSLC_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.frag -o ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.frag.spv
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.frag
        COMMENT "Compiling rmlui.frag to SPIR-V..."
    )
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.vert.spv
        COMMAND ${GLSLC_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.vert -o ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.vert.spv
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.vert
        COMMENT "Compiling forward_opaque.vert to SPIR-V..."
    )
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.frag.spv
        COMMAND ${GLSLC_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.frag -o ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.frag.spv
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.frag
        COMMENT "Compiling forward_opaque.frag to SPIR-V..."
    )
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.vert.spv
        COMMAND ${GLSLC_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.vert -o ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.vert.spv
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.vert
        COMMENT "Compiling debug_line.vert to SPIR-V..."
    )
    add_custom_command(
        OUTPUT ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.frag.spv
        COMMAND ${GLSLC_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.frag -o ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.frag.spv
        DEPENDS ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.frag
        COMMENT "Compiling debug_line.frag to SPIR-V..."
    )
    add_custom_target(compile_shaders ALL
        DEPENDS
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.vert.spv
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/rmlui.frag.spv
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.vert.spv
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/forward_opaque.frag.spv
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.vert.spv
            ${CMAKE_CURRENT_SOURCE_DIR}/shaders/debug_line.frag.spv
    )
    add_dependencies(client compile_shaders)
endif()

# Ensure compiled shaders are copied directly next to client.exe in bin/shaders
add_custom_target(copy_shaders ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/shaders
        ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/shaders
    COMMENT "Copying shaders to runtime output directory..."
)
if(TARGET compile_shaders)
    add_dependencies(copy_shaders compile_shaders)
endif()
add_dependencies(client copy_shaders)

# Ensure font assets are in assets/fonts
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/extern/RmlUi/Samples/assets/RobotoMono-Regular.ttf"
          "${CMAKE_CURRENT_SOURCE_DIR}/extern/RmlUi/Samples/assets/RobotoMono-Bold.ttf"
     DESTINATION "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")

# Ensure UI and game assets are copied directly next to client.exe in bin/assets
add_custom_target(copy_assets ALL
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        ${CMAKE_CURRENT_SOURCE_DIR}/assets
        ${CMAKE_RUNTIME_OUTPUT_DIRECTORY}/assets
    COMMENT "Copying UI and game assets to runtime output directory..."
)
add_dependencies(client copy_assets)

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(
        src/client/NetworkClient.cpp
        src/server/ServerMain.cpp
        PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-sign-conversion"
    )
    set_source_files_properties(
        src/client/renderer/VulkanContext.cpp
        src/client/renderer/VulkanDebug.cpp
        src/client/renderer/VulkanTextureUpload.cpp
        src/client/renderer/RmlUiRenderInterface.cpp
        src/client/ui/TelemetryHUD.cpp
        src/client/ClientConsoleOverlay.cpp
        src/client/HudOverlay.cpp
        PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-sign-conversion;-Wno-shadow;-Wno-unused-parameter;-Wno-unused-variable;-Wno-missing-field-initializers;-Wno-pedantic"
    )
endif()