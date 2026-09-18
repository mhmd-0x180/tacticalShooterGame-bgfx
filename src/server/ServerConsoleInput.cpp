// src/server/ServerConsoleInput.cpp
//
// Non-blocking stdin reader for the headless dedicated server.
//
// Design:
//   A single background thread blocks on std::getline(std::cin, ...).
//   Completed lines are pushed into a mutex-guarded queue.
//   PollConsoleInput() — called once per 128 Hz tick — drains that queue on
//   the main simulation thread and forwards each line to core::ExecuteCommand.
//
//   Shutdown:
//     StopConsoleInput() sets g_running to false, then closes stdin via
//     platform-specific EOF injection so the blocking getline unblocks, and
//     finally joins the thread.
//
#include "ServerConsoleInput.hpp"

#include "core/ConsoleVariables.hpp"
#include "core/Logger.hpp"

#include <atomic>
#include <iostream>
#include <mutex>
#include <queue>
#include <string>
#include <thread>

#if defined(_WIN32)
#  include <cstdio>
#  include <io.h>
#endif

namespace server {

// ---------------------------------------------------------------------------
// Internal state — intentionally plain statics (no dynamic-init order risk)
// ---------------------------------------------------------------------------

static std::atomic<bool>       g_running{false};
static std::thread             g_readerThread{};
static std::mutex              g_queueMtx{};
static std::queue<std::string> g_lineQueue{};

// ---------------------------------------------------------------------------
// Background thread: blocks on stdin, pushes complete lines
// ---------------------------------------------------------------------------

static void ReaderThreadFn() noexcept {
    std::string line;
    line.reserve(256);

    while (g_running.load(std::memory_order_relaxed)) {
        if (!std::getline(std::cin, line)) {
            // EOF or closed stdin — signal the main loop to stop reading
            break;
        }

        if (line.empty()) {
            continue;
        }

        {
            std::lock_guard<std::mutex> lock(g_queueMtx);
            g_lineQueue.push(line);
        }
    }
}

// ---------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------

void StartConsoleInput() noexcept {
    if (g_running.load(std::memory_order_relaxed)) {
        return; // already started
    }
    g_running.store(true, std::memory_order_relaxed);
    g_readerThread = std::thread(ReaderThreadFn);
    LOG_INFO(core::LogCategory::General, "[ConsoleInput] Background stdin reader started.");
}

void PollConsoleInput() noexcept {
    // Fast-path: skip the lock entirely when the queue is likely empty.
    // The queue is always written from a single background thread, so a
    // relaxed peek without the lock is safe as a pre-check (worst case we
    // grab the lock one tick late — that is fine for a console).
    if (g_lineQueue.empty()) {
        return;
    }

    // Drain all pending lines under a single lock acquisition.
    std::queue<std::string> local;
    {
        std::lock_guard<std::mutex> lock(g_queueMtx);
        std::swap(local, g_lineQueue);
    }

    while (!local.empty()) {
        const std::string& cmd = local.front();

        LOG_INFO(core::LogCategory::General, "[ConsoleInput] > %s", cmd.c_str());
        core::ExecuteCommand(cmd);

        local.pop();
    }
}

void StopConsoleInput() noexcept {
    if (!g_running.load(std::memory_order_relaxed)) {
        return;
    }

    g_running.store(false, std::memory_order_relaxed);

    // Force the blocking getline() to return by injecting EOF into stdin.
    // On Windows, close the underlying HANDLE; on POSIX, close fd 0.
#if defined(_WIN32)
    // Flushing and closing the CRT stdin handle unblocks getline on Windows.
    ::fflush(stdin);
    ::_close(0); // fd 0 == stdin
#else
    ::close(0);
#endif

    if (g_readerThread.joinable()) {
        g_readerThread.join();
    }

    LOG_INFO(core::LogCategory::General, "[ConsoleInput] Background stdin reader stopped.");
}

} // namespace server
