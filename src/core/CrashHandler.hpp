#pragma once

namespace core {

class CrashHandler {
public:
    /// Registers a top-level unhandled exception filter via SetUnhandledExceptionFilter.
    /// On crash, captures stack frames, writes a symbolicated crash_log.txt,
    /// and generates a crash_dump.dmp Windows minidump.
    static void Init() noexcept;
};

} // namespace core
