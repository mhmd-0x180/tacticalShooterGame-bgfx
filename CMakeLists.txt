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
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/VulkanMemoryAllocator/CMakeLists.txt")
    add_subdirectory(extern/VulkanMemoryAllocator EXCLUDE_FROM_ALL)
endif()

# 4. Jolt Physics Configuration
set(TARGET_UNIT_TESTS OFF CACHE BOOL "" FORCE)
set(TARGET_HELLO_WORLD OFF CACHE BOOL "" FORCE)
set(TARGET_PERFORMANCE_TEST OFF CACHE BOOL "" FORCE)
set(TARGET_SAMPLES OFF CACHE BOOL "" FORCE)
set(USE_STATIC_MSVC_RUNTIME_LIBRARY OFF CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/JoltPhysics/Build/CMakeLists.txt")
    add_subdirectory(extern/JoltPhysics/Build EXCLUDE_FROM_ALL)
elseif(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/JoltPhysics/CMakeLists.txt")
    add_subdirectory(extern/JoltPhysics EXCLUDE_FROM_ALL)
endif()

# 5. GameNetworkingSockets Configuration
set(BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(BUILD_TOOLS OFF CACHE BOOL "" FORCE)
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/extern/GameNetworkingSockets/CMakeLists.txt")
    add_subdirectory(extern/GameNetworkingSockets EXCLUDE_FROM_ALL)
endif()

# -----------------------------------------------------------------------------
# Target 1: libsimulation (Deterministic Static Simulation Library)
# -----------------------------------------------------------------------------
# Pure simulation library: zero rendering, zero windowing, zero direct sockets
add_library(simulation STATIC
    src/simulation/PlayerController.cpp
    src/simulation/WeaponSystem.cpp
    src/simulation/CollisionWorld.cpp
    src/simulation/KinematicMover.cpp
)
add_library(libsimulation ALIAS simulation)

target_include_directories(simulation
    PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        ${CMAKE_CURRENT_SOURCE_DIR}/include
)

target_link_libraries(simulation
    PUBLIC
        project_warnings_and_optimizations
        Jolt
        Threads::Threads
)

# -----------------------------------------------------------------------------
# Target 2: server (Headless Dedicated Server Executable)
# -----------------------------------------------------------------------------
add_executable(server
    src/server/ServerMain.cpp
    src/server/LagCompensator.cpp
)

target_include_directories(server
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/server
)

target_link_libraries(server
    PRIVATE
        simulation
        project_warnings_and_optimizations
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
    src/client/renderer/VulkanContext.cpp
    src/client/renderer/RenderPassForward.cpp
    src/client/renderer/ClusteredLighting.cpp
    src/client/renderer/MeshBuffer.cpp
    src/client/renderer/ForwardRenderer.cpp
)

target_include_directories(client
    PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/client
        ${Vulkan_INCLUDE_DIRS}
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

if(WIN32)
    target_link_libraries(client PRIVATE ws2_32)
endif()
