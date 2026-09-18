#pragma once

namespace server {

/// Spawns the background stdin reader thread.
/// Must be called once before the server tick loop begins.
void StartConsoleInput() noexcept;

/// Drains all queued lines and calls ExecuteCommand() for each.
/// Call once per server tick from the main simulation thread.
void PollConsoleInput() noexcept;

/// Signals the background reader thread to stop and joins it cleanly.
/// Must be called during server shutdown after the tick loop exits.
void StopConsoleInput() noexcept;

} // namespace server
