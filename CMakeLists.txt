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

if(MINGW)
    # Prefer static libraries (.a) over shared (.dll.a) when finding packages in MSYS2
    set(CMAKE_FIND_LIBRARY_SUFFIXES ".a" ${CMAKE_FIND_LIBRARY_SUFFIXES})
    set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -static -static-libgcc -static-libstdc++ -Wl,-Bstatic,--whole-archive -lwinpthread -Wl,--no-whole-archive")
endif()

# -----------------------------------------------------------------------------
# Ninja & Parallel Build Acceleration
# -----------------------------------------------------------------------------
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(CMAKE_GENERATOR MATCHES "Ninja")
    message(STATUS "[Build System] Configured with Ninja generator for ultra-fast parallel builds.")
    if(MSVC)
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
        -g1                 # Minimal debug line tables for fast links and stack traces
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
endif()

# -----------------------------------------------------------------------------
# Automatic AAA Build Version Header Generation
# -----------------------------------------------------------------------------
set(BUILD_VERSION_HEADER "${CMAKE_CURRENT_SOURCE_DIR}/src/core/BuildVersion.gen.hpp")

# Determine build metadata variables
if(WIN32)
    set(BUILD_PLATFORM_STR "Windows")
elseif(APPLE)
    set(BUILD_PLATFORM_STR "macOS")
elseif(UNIX)
    set(BUILD_PLATFORM_STR "Linux")
else()
    set(BUILD_PLATFORM_STR "${CMAKE_SYSTEM_NAME}")
endif()

if(CMAKE_SIZEOF_VOID_P EQUAL 8)
    set(BUILD_ARCH_STR "x64")
else()
    set(BUILD_ARCH_STR "x86")
endif()

set(BUILD_COMPILER_STR "${CMAKE_CXX_COMPILER_ID} ${CMAKE_CXX_COMPILER_VERSION}")
set(BUILD_CONFIG_STR "$<IF:$<BOOL:$<CONFIG>>,$<CONFIG>,${CMAKE_BUILD_TYPE}>")

# Execute generation at configure time so headers exist immediately
execute_process(
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -DOUTPUT_FILE=${BUILD_VERSION_HEADER}
        -DVERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        -DVERSION_MINOR=${PROJECT_VERSION_MINOR}
        -DVERSION_PATCH=${PROJECT_VERSION_PATCH}
        -DBUILD_CONFIG=${CMAKE_BUILD_TYPE}
        -DBUILD_PLATFORM=${BUILD_PLATFORM_STR}
        -DBUILD_ARCH=${BUILD_ARCH_STR}
        -DBUILD_COMPILER=${BUILD_COMPILER_STR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateBuildVersion.cmake
)

# Custom target executed on every build so commit hash / dirty state updates seamlessly
add_custom_target(generate_build_version
    COMMAND ${CMAKE_COMMAND}
        -DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}
        -DOUTPUT_FILE=${BUILD_VERSION_HEADER}
        -DVERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        -DVERSION_MINOR=${PROJECT_VERSION_MINOR}
        -DVERSION_PATCH=${PROJECT_VERSION_PATCH}
        -DBUILD_CONFIG=${CMAKE_BUILD_TYPE}
        -DBUILD_PLATFORM=${BUILD_PLATFORM_STR}
        -DBUILD_ARCH=${BUILD_ARCH_STR}
        -DBUILD_COMPILER=${BUILD_COMPILER_STR}
        -P ${CMAKE_CURRENT_SOURCE_DIR}/cmake/GenerateBuildVersion.cmake
    BYPRODUCTS ${BUILD_VERSION_HEADER}
    COMMENT "Checking and generating build version metadata..."
)

# -----------------------------------------------------------------------------
# System & Graphics Dependencies
# -----------------------------------------------------------------------------
find_package(Threads REQUIRED)

# -----------------------------------------------------------------------------
# Submodules in extern/ (Third-party)
# -----------------------------------------------------------------------------
# Force static linking for external packages & submodules
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(Protobuf_USE_STATIC_LIBS ON CACHE BOOL "" FORCE)
set(protobuf_MODULE_COMPATIBLE ON CACHE BOOL "" FORCE)

# 1. SDL3 Configuration
set(SDL_TESTS OFF CACHE BOOL "" FORCE)
set(SDL_SHARED OFF CACHE BOOL "" FORCE)
set(SDL_STATIC ON CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/SDL3/CMakeLists.txt")
    add_subdirectory(extern/SDL3 EXCLUDE_FROM_ALL)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/SDL/CMakeLists.txt")
    add_subdirectory(extern/SDL EXCLUDE_FROM_ALL)
endif()

# 2. Jolt Physics Configuration
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)

# Workaround for GCC PR target/54412 on 64-bit Windows:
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
if(WIN32)
    set(USE_CRYPTO "BCrypt" CACHE STRING "Crypto library for AES/SHA256" FORCE)
    set(USE_CRYPTO25519 "BCrypt" CACHE STRING "Crypto library for Ed25519/Curve25519" FORCE)
else()
    set(USE_CRYPTO "OpenSSL" CACHE STRING "Crypto library for AES/SHA256" FORCE)
    set(USE_CRYPTO25519 "OpenSSL" CACHE STRING "Crypto library for Ed25519/Curve25519" FORCE)
endif()

set(BUILD_SHARED_LIB OFF CACHE BOOL "" FORCE)
set(BUILD_STATIC_LIB ON CACHE BOOL "" FORCE)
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

# 7. bgfx, bx, bimg, bgfx.cmake Configuration
set(BGFX_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_TEXTURE OFF CACHE BOOL "" FORCE)
set(BGFX_BUILD_TOOLS_GEOMETRY OFF CACHE BOOL "" FORCE)
set(BGFX_INSTALL OFF CACHE BOOL "" FORCE)

# Point bgfx.cmake to sibling submodule directories in extern/
set(BX_DIR "${CMAKE_CURRENT_SOURCE_DIR}/extern/bx" CACHE PATH "Location of bx." FORCE)
set(BIMG_DIR "${CMAKE_CURRENT_SOURCE_DIR}/extern/bimg" CACHE PATH "Location of bimg." FORCE)
set(BGFX_DIR "${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx" CACHE PATH "Location of bgfx." FORCE)

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx.cmake/CMakeLists.txt")
    add_subdirectory(extern/bgfx.cmake EXCLUDE_FROM_ALL)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/CMakeLists.txt")
    add_subdirectory(extern/bgfx EXCLUDE_FROM_ALL)
endif()

# -----------------------------------------------------------------------------
# Target 1: libsimulation (Deterministic Static Simulation Library)
# -----------------------------------------------------------------------------
add_library(simulation STATIC
    src/core/CrashHandler.cpp
    src/core/BuildVersion.cpp
    src/core/Logger.cpp
    src/core/ConsoleVariables.cpp
    src/simulation/PlayerController.cpp
    src/simulation/WeaponSystem.cpp
    src/simulation/CollisionWorld.cpp
    src/simulation/SimulationThread.cpp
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
        src/core/LanDiscovery.cpp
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
    src/server/ServerMapLoader.cpp
    src/server/LagCompensator.cpp
    src/server/HitscanResolver.cpp
    src/server/ServerConsoleInput.cpp
    src/server/BotController.cpp
    src/core/LanDiscovery.cpp
    src/core/EntityRegistry.cpp
    src/core/JobSystem.cpp
    src/core/GltfLoader.cpp
    src/core/vfs/VirtualFileSystem.cpp
)

target_compile_definitions(server PRIVATE HEADLESS_SERVER=1)

target_include_directories(server
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/server
    SYSTEM PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/GameNetworkingSockets/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/cgltf
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/stb
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/SDL3/include
)

target_link_libraries(server
    PRIVATE
        simulation
        project_warnings_and_optimizations
        SDL3::SDL3
        Threads::Threads
)

if(TARGET GameNetworkingSockets_s)
    target_link_libraries(server PRIVATE GameNetworkingSockets_s)
else()
    target_link_libraries(server PRIVATE GameNetworkingSockets)
endif()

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
    src/client/renderer/BgfxRenderer.cpp
    src/client/renderer/RmlUiSystemInterface.cpp
    src/client/renderer/RmlUiRenderInterface.cpp
    src/client/audio/AudioSystem.cpp
    src/server/ServerMapLoader.cpp
    src/core/LanDiscovery.cpp
    src/core/EntityRegistry.cpp
    src/core/JobSystem.cpp
    src/core/GltfLoader.cpp
    src/core/vfs/VirtualFileSystem.cpp
)

target_include_directories(client
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/client
    SYSTEM PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/extern
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/bx/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/bimg/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/GameNetworkingSockets/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/SDL3/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/RmlUi/Include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/cgltf
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/stb
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/miniaudio
)

target_link_libraries(client
    PRIVATE
        simulation
        project_warnings_and_optimizations
        bgfx
        bx
        bimg
        SDL3::SDL3
        Threads::Threads
)

if(TARGET GameNetworkingSockets_s)
    target_link_libraries(client PRIVATE GameNetworkingSockets_s)
else()
    target_link_libraries(client PRIVATE GameNetworkingSockets)
endif()

if(TARGET rmlui_core)
    target_link_libraries(client PRIVATE rmlui_core)
elseif(TARGET rmlui)
    target_link_libraries(client PRIVATE rmlui)
endif()
target_compile_definitions(client PRIVATE RMLUI_STATIC_LIB)

if(WIN32)
    # Windows system libraries and transitive static dependencies for FreeType and HarfBuzz
    # Note: dwrite must come after harfbuzz because the linker resolves symbols from left to right.
    target_link_libraries(client PRIVATE
        ws2_32 d3d11 dxgi
        harfbuzz graphite2 dwrite png z brotlidec brotlicommon bz2 dwrite
    )
endif()

# -----------------------------------------------------------------------------
# Target 4: Standalone Asset Pipeline Tools (MapBaker, ModelBaker, PakTool, AssetCooker)
# -----------------------------------------------------------------------------
add_executable(MapBaker
    src/tools/MapBaker.cpp
    src/core/Logger.cpp
)
target_include_directories(MapBaker
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
    SYSTEM PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/cgltf
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/JoltPhysics
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/bx/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/bimg/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern
)
target_link_libraries(MapBaker
    PRIVATE
        project_warnings_and_optimizations
        Jolt
        SDL3::SDL3
        bimg_encode
        bimg
        bx
        Threads::Threads
)
if(WIN32)
    target_link_libraries(MapBaker PRIVATE dbghelp ws2_32)
endif()

add_executable(ModelBaker
    src/tools/ModelBaker.cpp
    src/core/GltfLoader.cpp
    src/core/Logger.cpp
    src/core/vfs/VirtualFileSystem.cpp
)
target_include_directories(ModelBaker
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
    SYSTEM PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/cgltf
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/JoltPhysics
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/bx/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/bimg/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern
)
target_link_libraries(ModelBaker
    PRIVATE
        project_warnings_and_optimizations
        Jolt
        SDL3::SDL3
        bimg_encode
        bimg
        bx
        Threads::Threads
)
if(WIN32)
    target_link_libraries(ModelBaker PRIVATE dbghelp ws2_32)
endif()

add_executable(PakTool
    src/tools/PakTool.cpp
)
target_include_directories(PakTool
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
)
target_link_libraries(PakTool
    PRIVATE
        project_warnings_and_optimizations
        Threads::Threads
)

add_executable(AssetCooker
    src/tools/AssetCooker.cpp
    src/core/GltfLoader.cpp
    src/core/Logger.cpp
    src/core/vfs/VirtualFileSystem.cpp
)
target_include_directories(AssetCooker
    PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src
    SYSTEM PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/cgltf
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/JoltPhysics
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/bx/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern/bimg/include
        ${CMAKE_CURRENT_SOURCE_DIR}/extern
)
target_link_libraries(AssetCooker
    PRIVATE
        project_warnings_and_optimizations
        Jolt
        SDL3::SDL3
        bimg_encode
        bimg
        bx
        Threads::Threads
)
if(WIN32)
    target_link_libraries(AssetCooker PRIVATE dbghelp ws2_32)
endif()

# -----------------------------------------------------------------------------
# bgfx Shader Compilation
# -----------------------------------------------------------------------------
set(BGFX_SHADERS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/shaders")
set(BGFX_SHADER_OUT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/assets/baked/shaders")

file(MAKE_DIRECTORY "${BGFX_SHADER_OUT_DIR}/dx11")
file(MAKE_DIRECTORY "${BGFX_SHADER_OUT_DIR}/spirv")

# If bgfx.cmake's bgfx_compile_shaders is defined, use it with TYPE flags
if(COMMAND bgfx_compile_shaders)
    bgfx_compile_shaders(
        TYPE VERTEX
        SHADERS
            ${BGFX_SHADERS_DIR}/vs_forward.sc
            ${BGFX_SHADERS_DIR}/vs_line.sc
            ${BGFX_SHADERS_DIR}/vs_map.sc
        VARYING_DEF ${BGFX_SHADERS_DIR}/varying.def.sc
        OUTPUT_DIR ${BGFX_SHADER_OUT_DIR}
        INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
    )
    bgfx_compile_shaders(
        TYPE VERTEX
        SHADERS
            ${BGFX_SHADERS_DIR}/vs_rmlui.sc
        VARYING_DEF ${BGFX_SHADERS_DIR}/varying.def.sc
        OUTPUT_DIR ${BGFX_SHADER_OUT_DIR}
        INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
    )
    bgfx_compile_shaders(
        TYPE FRAGMENT
        SHADERS
            ${BGFX_SHADERS_DIR}/fs_forward.sc
            ${BGFX_SHADERS_DIR}/fs_line.sc
            ${BGFX_SHADERS_DIR}/fs_rmlui.sc
            ${BGFX_SHADERS_DIR}/fs_map.sc
        VARYING_DEF ${BGFX_SHADERS_DIR}/varying.def.sc
        OUTPUT_DIR ${BGFX_SHADER_OUT_DIR}
        INCLUDE_DIRS ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
    )
endif()

# Fallback / explicit custom commands for shaderc
if(TARGET shaderc)
    # DX11
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/dx11/vs_forward.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/vs_forward.sc -o ${BGFX_SHADER_OUT_DIR}/dx11/vs_forward.bin --type vertex --platform windows -p s_5_0 -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/vs_forward.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling vs_forward.sc to DX11..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/dx11/fs_forward.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/fs_forward.sc -o ${BGFX_SHADER_OUT_DIR}/dx11/fs_forward.bin --type fragment --platform windows -p s_5_0 -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/fs_forward.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling fs_forward.sc to DX11..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/dx11/vs_line.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/vs_line.sc -o ${BGFX_SHADER_OUT_DIR}/dx11/vs_line.bin --type vertex --platform windows -p s_5_0 -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/vs_line.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling vs_line.sc to DX11..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/dx11/fs_line.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/fs_line.sc -o ${BGFX_SHADER_OUT_DIR}/dx11/fs_line.bin --type fragment --platform windows -p s_5_0 -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/fs_line.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling fs_line.sc to DX11..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/dx11/vs_rmlui.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/vs_rmlui.sc -o ${BGFX_SHADER_OUT_DIR}/dx11/vs_rmlui.bin --type vertex --platform windows -p s_5_0 -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/vs_rmlui.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling vs_rmlui.sc to DX11..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/dx11/fs_rmlui.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/fs_rmlui.sc -o ${BGFX_SHADER_OUT_DIR}/dx11/fs_rmlui.bin --type fragment --platform windows -p s_5_0 -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/fs_rmlui.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling fs_rmlui.sc to DX11..."
    )

    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/dx11/vs_map.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/vs_map.sc -o ${BGFX_SHADER_OUT_DIR}/dx11/vs_map.bin --type vertex --platform windows -p s_5_0 -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/vs_map.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling vs_map.sc to DX11..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/dx11/fs_map.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/fs_map.sc -o ${BGFX_SHADER_OUT_DIR}/dx11/fs_map.bin --type fragment --platform windows -p s_5_0 -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/fs_map.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling fs_map.sc to DX11..."
    )

    # SPIR-V (Vulkan)
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/spirv/vs_forward.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/vs_forward.sc -o ${BGFX_SHADER_OUT_DIR}/spirv/vs_forward.bin --type vertex --platform windows -p spirv -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/vs_forward.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling vs_forward.sc to SPIR-V (Vulkan)..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/spirv/fs_forward.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/fs_forward.sc -o ${BGFX_SHADER_OUT_DIR}/spirv/fs_forward.bin --type fragment --platform windows -p spirv -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/fs_forward.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling fs_forward.sc to SPIR-V (Vulkan)..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/spirv/vs_line.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/vs_line.sc -o ${BGFX_SHADER_OUT_DIR}/spirv/vs_line.bin --type vertex --platform windows -p spirv -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/vs_line.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling vs_line.sc to SPIR-V (Vulkan)..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/spirv/fs_line.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/fs_line.sc -o ${BGFX_SHADER_OUT_DIR}/spirv/fs_line.bin --type fragment --platform windows -p spirv -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/fs_line.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling fs_line.sc to SPIR-V (Vulkan)..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/spirv/vs_rmlui.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/vs_rmlui.sc -o ${BGFX_SHADER_OUT_DIR}/spirv/vs_rmlui.bin --type vertex --platform windows -p spirv -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/vs_rmlui.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling vs_rmlui.sc to SPIR-V (Vulkan)..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/spirv/fs_rmlui.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/fs_rmlui.sc -o ${BGFX_SHADER_OUT_DIR}/spirv/fs_rmlui.bin --type fragment --platform windows -p spirv -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/fs_rmlui.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling fs_rmlui.sc to SPIR-V (Vulkan)..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/spirv/vs_map.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/vs_map.sc -o ${BGFX_SHADER_OUT_DIR}/spirv/vs_map.bin --type vertex --platform windows -p spirv -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/vs_map.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling vs_map.sc to SPIR-V (Vulkan)..."
    )
    add_custom_command(
        OUTPUT ${BGFX_SHADER_OUT_DIR}/spirv/fs_map.bin
        COMMAND shaderc -f ${BGFX_SHADERS_DIR}/fs_map.sc -o ${BGFX_SHADER_OUT_DIR}/spirv/fs_map.bin --type fragment --platform windows -p spirv -O 3 --varyingdef ${BGFX_SHADERS_DIR}/varying.def.sc -i ${CMAKE_CURRENT_SOURCE_DIR}/extern/bgfx/src
        DEPENDS ${BGFX_SHADERS_DIR}/fs_map.sc ${BGFX_SHADERS_DIR}/varying.def.sc
        COMMENT "Compiling fs_map.sc to SPIR-V (Vulkan)..."
    )

    add_custom_target(compile_bgfx_shaders ALL
        DEPENDS
            ${BGFX_SHADER_OUT_DIR}/dx11/vs_forward.bin
            ${BGFX_SHADER_OUT_DIR}/dx11/fs_forward.bin
            ${BGFX_SHADER_OUT_DIR}/dx11/vs_line.bin
            ${BGFX_SHADER_OUT_DIR}/dx11/fs_line.bin
            ${BGFX_SHADER_OUT_DIR}/dx11/vs_rmlui.bin
            ${BGFX_SHADER_OUT_DIR}/dx11/fs_rmlui.bin
            ${BGFX_SHADER_OUT_DIR}/dx11/vs_map.bin
            ${BGFX_SHADER_OUT_DIR}/dx11/fs_map.bin
            ${BGFX_SHADER_OUT_DIR}/spirv/vs_forward.bin
            ${BGFX_SHADER_OUT_DIR}/spirv/fs_forward.bin
            ${BGFX_SHADER_OUT_DIR}/spirv/vs_line.bin
            ${BGFX_SHADER_OUT_DIR}/spirv/fs_line.bin
            ${BGFX_SHADER_OUT_DIR}/spirv/vs_rmlui.bin
            ${BGFX_SHADER_OUT_DIR}/spirv/fs_rmlui.bin
            ${BGFX_SHADER_OUT_DIR}/spirv/vs_map.bin
            ${BGFX_SHADER_OUT_DIR}/spirv/fs_map.bin
    )
    add_dependencies(client compile_bgfx_shaders)
endif()

file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/extern/RmlUi/Samples/assets/RobotoMono-Regular.ttf"
          "${CMAKE_CURRENT_SOURCE_DIR}/extern/RmlUi/Samples/assets/RobotoMono-Bold.ttf"
     DESTINATION "${CMAKE_CURRENT_SOURCE_DIR}/assets/fonts")

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    set_source_files_properties(
        src/client/NetworkClient.cpp
        src/server/ServerMain.cpp
        PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-sign-conversion"
    )
    set_source_files_properties(
        src/client/renderer/BgfxRenderer.cpp
        src/client/ui/TelemetryHUD.cpp
        src/client/ClientConsoleOverlay.cpp
        src/client/HudOverlay.cpp
        src/core/GltfLoader.cpp
        src/server/ServerMapLoader.cpp
        src/tools/MapBaker.cpp
        src/tools/ModelBaker.cpp
        PROPERTIES COMPILE_OPTIONS "-Wno-conversion;-Wno-sign-conversion;-Wno-shadow;-Wno-unused-parameter;-Wno-unused-variable;-Wno-missing-field-initializers;-Wno-pedantic"
    )
endif()