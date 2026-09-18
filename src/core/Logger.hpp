#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <format>
#include <atomic>
#include <functional>

namespace core {

// -----------------------------------------------------------------------------
// 1. Log Levels
// -----------------------------------------------------------------------------
enum class LogLevel : uint8_t {
    Trace = 0,
    Debug,
    Info,
    Warn,
    Error,
    Fatal
};

// -----------------------------------------------------------------------------
// 2. Subsystem Categories
// -----------------------------------------------------------------------------
enum class LogCategory : uint8_t {
    General = 0,
    Net,
    Physics,
    Render,
    Resource,
    Sim,
    Entity,
    Console
};

// Short display string converters with fixed-width brackets for column alignment
[[nodiscard]] constexpr std::string_view ToString(LogLevel level) noexcept {
    switch (level) {
        case LogLevel::Trace: return "[TRACE]";
        case LogLevel::Debug: return "[DEBUG]";
        case LogLevel::Info:  return "[INFO ]";
        case LogLevel::Warn:  return "[WARN ]";
        case LogLevel::Error: return "[ERROR]";
        case LogLevel::Fatal: return "[FATAL]";
    }
    return "[UNK  ]";
}

[[nodiscard]] constexpr std::string_view ToString(LogCategory category) noexcept {
    switch (category) {
        case LogCategory::General:  return "[GEN ]";
        case LogCategory::Net:      return "[NET ]";
        case LogCategory::Physics:  return "[PHYS]";
        case LogCategory::Render:   return "[RNDR]";
        case LogCategory::Resource: return "[RES ]";
        case LogCategory::Sim:      return "[SIM ]";
        case LogCategory::Entity:   return "[ENT ]";
        case LogCategory::Console:  return "[CVAR]";
    }
    return "[GEN ]";
}

// -----------------------------------------------------------------------------
// 3. Logger Core Interface
// -----------------------------------------------------------------------------
/// Callback type invoked on every emitted log line (already formatted, with trailing newline).
/// Must be non-null when registered. Called under the internal sink mutex — keep it fast.
using LogSinkFn = std::function<void(LogLevel, LogCategory, std::string_view)>;

class Logger {
public:
    /// Initializes logging system, creates logs/ directory, and opens timestamped file.
    static void Init(const std::string& processName);

    /// Flushes and closes file sink cleanly.
    static void Shutdown() noexcept;

    /// Sets the runtime minimum logging level.
    static void SetMinLevel(LogLevel level) noexcept;

    /// Retrieves the current minimum logging level.
    [[nodiscard]] static LogLevel GetMinLevel() noexcept;

    /// Inline level check for short-circuiting before argument evaluation or formatting
    [[nodiscard]] static inline bool IsEnabled(LogLevel level) noexcept {
        return static_cast<uint8_t>(level) >= s_minLevel.load(std::memory_order_relaxed);
    }

    /// Internal thread-safe sink writer (called after message formatting)
    static void WriteLog(LogLevel level, LogCategory category, std::string_view message);

    /// Primary log entrypoint with std::format compile-time string validation
    template <typename... Args>
    static void Log(LogLevel level, LogCategory category, std::format_string<Args...> fmt, Args&&... args) {
        if constexpr (sizeof...(Args) == 0) {
            WriteLog(level, category, fmt.get());
        } else {
            std::string msg = std::format(fmt, std::forward<Args>(args)...);
            WriteLog(level, category, msg);
        }
    }

    // -------------------------------------------------------------------------
    // Log-sink registration (at most MAX_EXTRA_SINKS simultaneous callbacks)
    // Use a cookie returned by RegisterLogSink to unregister later.
    // -------------------------------------------------------------------------
    static constexpr size_t MAX_EXTRA_SINKS = 4;

    /// Register a callback invoked synchronously on every WriteLog call.
    /// Returns an opaque cookie (>= 1) to pass to UnregisterLogSink, or 0 on failure.
    static size_t RegisterLogSink(LogSinkFn fn) noexcept;

    /// Unregister the sink with the given cookie (obtained from RegisterLogSink).
    static void UnregisterLogSink(size_t cookie) noexcept;

private:
    static inline std::atomic<uint8_t> s_minLevel{ static_cast<uint8_t>(LogLevel::Info) };
};

// Global lifecycle helper functions
inline void InitLogger(const std::string& processName) {
    Logger::Init(processName);
}

inline void ShutdownLogger() noexcept {
    Logger::Shutdown();
}

inline void SetMinLevel(LogLevel level) noexcept {
    Logger::SetMinLevel(level);
}

inline LogLevel GetMinLevel() noexcept {
    return Logger::GetMinLevel();
}

} // namespace core

// -----------------------------------------------------------------------------
// 4. Primary Call-Site Macros
// -----------------------------------------------------------------------------
#define LOG_TRACE(category, ...) \
    do { \
        if (::core::Logger::IsEnabled(::core::LogLevel::Trace)) { \
            ::core::Logger::Log(::core::LogLevel::Trace, (category), __VA_ARGS__); \
        } \
    } while (false)

#define LOG_DEBUG(category, ...) \
    do { \
        if (::core::Logger::IsEnabled(::core::LogLevel::Debug)) { \
            ::core::Logger::Log(::core::LogLevel::Debug, (category), __VA_ARGS__); \
        } \
    } while (false)

#define LOG_INFO(category, ...) \
    do { \
        if (::core::Logger::IsEnabled(::core::LogLevel::Info)) { \
            ::core::Logger::Log(::core::LogLevel::Info, (category), __VA_ARGS__); \
        } \
    } while (false)

#define LOG_WARN(category, ...) \
    do { \
        if (::core::Logger::IsEnabled(::core::LogLevel::Warn)) { \
            ::core::Logger::Log(::core::LogLevel::Warn, (category), __VA_ARGS__); \
        } \
    } while (false)

#define LOG_ERROR(category, ...) \
    do { \
        if (::core::Logger::IsEnabled(::core::LogLevel::Error)) { \
            ::core::Logger::Log(::core::LogLevel::Error, (category), __VA_ARGS__); \
        } \
    } while (false)

#define LOG_FATAL(category, ...) \
    do { \
        if (::core::Logger::IsEnabled(::core::LogLevel::Fatal)) { \
            ::core::Logger::Log(::core::LogLevel::Fatal, (category), __VA_ARGS__); \
        } \
    } while (false)
