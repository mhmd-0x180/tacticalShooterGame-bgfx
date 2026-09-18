#include "core/Logger.hpp"

#include <iostream>
#include <fstream>
#include <mutex>
#include <chrono>
#include <ctime>
#include <filesystem>
#include <cstdio>

namespace core {

namespace {

// Internal sink state
std::mutex    g_sinkMutex{};
std::ofstream g_fileStream{};
bool          g_initialized{false};

// Extra registered log sinks (e.g., in-game console overlay)
struct ExtraSink {
    size_t          cookie{0}; // 0 = empty slot
    core::LogSinkFn fn;
};
std::array<ExtraSink, core::Logger::MAX_EXTRA_SINKS> g_extraSinks{};
size_t g_nextCookie{1};

// Formats timestamp as "[HH:MM:SS.mmm]"
std::string GetTimestampString() {
    using namespace std::chrono;
    const auto now       = system_clock::now();
    const auto totalMs   = duration_cast<milliseconds>(now.time_since_epoch());
    const auto totalSecs = duration_cast<seconds>(totalMs);
    const auto millis    = totalMs - totalSecs;

    const std::time_t timeT = system_clock::to_time_t(now);
    std::tm tmBuffer{};

#if defined(_WIN32)
    localtime_s(&tmBuffer, &timeT);
#else
    localtime_r(&timeT, &tmBuffer);
#endif

    return std::format(
        "[{:02d}:{:02d}:{:02d}.{:03d}]",
        tmBuffer.tm_hour,
        tmBuffer.tm_min,
        tmBuffer.tm_sec,
        static_cast<uint32_t>(millis.count())
    );
}

// Formats timestamp for log filename "YYYY-MM-DD_HHMMSS"
std::string GetFilenameTimestampString() {
    using namespace std::chrono;
    const auto now   = system_clock::now();
    const auto timeT = system_clock::to_time_t(now);
    std::tm tmBuffer{};

#if defined(_WIN32)
    localtime_s(&tmBuffer, &timeT);
#else
    localtime_r(&timeT, &tmBuffer);
#endif

    return std::format(
        "{:04d}-{:02d}-{:02d}_{:02d}{:02d}{:02d}",
        static_cast<uint32_t>(tmBuffer.tm_year + 1900),
        static_cast<uint32_t>(tmBuffer.tm_mon + 1),
        static_cast<uint32_t>(tmBuffer.tm_mday),
        static_cast<uint32_t>(tmBuffer.tm_hour),
        static_cast<uint32_t>(tmBuffer.tm_min),
        static_cast<uint32_t>(tmBuffer.tm_sec)
    );
}

} // anonymous namespace

void Logger::Init(const std::string& processName) {
    std::lock_guard<std::mutex> lock(g_sinkMutex);

    if (g_fileStream.is_open()) {
        g_fileStream.flush();
        g_fileStream.close();
    }

    namespace fs = std::filesystem;
    std::error_code ec;
    fs::create_directories("logs", ec);

    const std::string safeName = processName.empty() ? "app" : processName;
    const std::string logPath  = std::format("logs/{}_{}.log", safeName, GetFilenameTimestampString());

    g_fileStream.open(logPath, std::ios::out | std::ios::app);
    if (!g_fileStream.is_open()) {
        std::cerr << "[Logger] Failed to create log file: " << logPath << std::endl;
    }

    g_initialized = true;
}

void Logger::Shutdown() noexcept {
    std::lock_guard<std::mutex> lock(g_sinkMutex);

    if (g_fileStream.is_open()) {
        g_fileStream.flush();
        g_fileStream.close();
    }

    g_initialized = false;
}

void Logger::SetMinLevel(LogLevel level) noexcept {
    s_minLevel.store(static_cast<uint8_t>(level), std::memory_order_relaxed);
}

LogLevel Logger::GetMinLevel() noexcept {
    return static_cast<LogLevel>(s_minLevel.load(std::memory_order_relaxed));
}

void Logger::WriteLog(LogLevel level, LogCategory category, std::string_view message) {
    // 1. Format entire line outside the lock to minimize contention
    const std::string timestamp = GetTimestampString();
    const std::string line = std::format("{} {} {} {}\n", timestamp, ToString(level), ToString(category), message);

    // 2. Serialize write to stdout/stderr, log file, and extra sinks under mutex
    {
        std::lock_guard<std::mutex> lock(g_sinkMutex);

        FILE* target = (level == LogLevel::Error || level == LogLevel::Fatal) ? stderr : stdout;
        std::fwrite(line.data(), 1, line.size(), target);

        if (g_fileStream.is_open()) {
            g_fileStream.write(line.data(), static_cast<std::streamsize>(line.size()));
        }

        // Dispatch to registered extra sinks (e.g. in-game console overlay)
        for (const auto& s : g_extraSinks) {
            if (s.cookie != 0 && s.fn) {
                s.fn(level, category, line);
            }
        }

        // Fatal logs flush all sinks immediately before returning
        if (level == LogLevel::Fatal) {
            std::fflush(stderr);
            std::fflush(stdout);
            if (g_fileStream.is_open()) {
                g_fileStream.flush();
            }
        }
    }
}

size_t Logger::RegisterLogSink(LogSinkFn fn) noexcept {
    if (!fn) return 0;
    std::lock_guard<std::mutex> lock(g_sinkMutex);
    for (auto& s : g_extraSinks) {
        if (s.cookie == 0) {
            s.cookie = g_nextCookie++;
            s.fn = std::move(fn);
            return s.cookie;
        }
    }
    return 0; // no free slot
}

void Logger::UnregisterLogSink(size_t cookie) noexcept {
    if (cookie == 0) return;
    std::lock_guard<std::mutex> lock(g_sinkMutex);
    for (auto& s : g_extraSinks) {
        if (s.cookie == cookie) {
            s.cookie = 0;
            s.fn = {};
            return;
        }
    }
}

} // namespace core
