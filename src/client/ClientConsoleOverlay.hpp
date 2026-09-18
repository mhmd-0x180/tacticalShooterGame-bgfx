#pragma once
// src/client/ClientConsoleOverlay.hpp
//
// In-game developer console overlay backed entirely by RmlUi.
// Loads assets/ui/console.rml into an existing Rml::Context (one document
// among many — no second context created).
//
// Lifecycle:
//   Init()       — call once after Rml::Initialise() and Context creation.
//   Shutdown()   — call during client shutdown before Rml::Shutdown().
//   ProcessEvent — route SDL3 events through here before the input manager.
//                  Returns true if the event was consumed (console is open).
//   Update()     — call once per frame from the main loop.
//
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#include <RmlUi/Core.h>
#include <RmlUi/Core/Context.h>
#include <RmlUi/Core/ElementDocument.h>
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <SDL3/SDL.h>

#include "core/Logger.hpp"

#include <array>
#include <cstddef>
#include <string>

namespace client {

class ClientConsoleOverlay {
public:
    ClientConsoleOverlay() noexcept = default;
    ~ClientConsoleOverlay() noexcept;

    // Non-copyable
    ClientConsoleOverlay(const ClientConsoleOverlay&) = delete;
    ClientConsoleOverlay& operator=(const ClientConsoleOverlay&) = delete;

    /// Load console.rml into the existing context; register the log sink.
    /// @param rmlPath  Filesystem path to console.rml (tried as-is, then prefixed with "bin/").
    bool Init(Rml::Context* context,
              SDL_Window* window = nullptr,
              const std::string& rmlPath = "assets/ui/console.rml") noexcept;

    /// Unregister the log sink and close the document.
    void Shutdown() noexcept;

    /// Route an SDL3 event.  Returns true if the event was consumed and
    /// should NOT be forwarded to gameplay input.
    [[nodiscard]] bool ProcessEvent(const SDL_Event& event) noexcept;

    /// @returns true while the console panel is visible.
    [[nodiscard]] bool IsOpen() const noexcept { return m_open; }

private:
    // ── Visibility helpers ────────────────────────────────────────────────
    void Show() noexcept;
    void Hide() noexcept;

    // ── Submission & history ──────────────────────────────────────────────
    void Submit() noexcept;
    void HistoryUp() noexcept;
    void HistoryDown() noexcept;

    // ── DOM helpers ───────────────────────────────────────────────────────
    void AppendLine(const Rml::String& text, const char* cssClass) noexcept;
    void TrimOutputLines() noexcept;
    void ClearOutput() noexcept;

    // ── State ─────────────────────────────────────────────────────────────
    Rml::Context*         m_context{nullptr};
    SDL_Window*           m_window{nullptr};
    Rml::ElementDocument* m_document{nullptr};

    /// Weak pointer into the DOM — valid for the lifetime of m_document.
    Rml::ElementFormControlInput* m_inputEl{nullptr};

    bool   m_open{false};
    size_t m_logSinkCookie{0};

    // Fixed-capacity history ring buffer (no heap allocation)
    static constexpr size_t HISTORY_CAP = 64;
    std::array<std::string, HISTORY_CAP> m_history{};
    size_t m_historyHead{0};  // index of the oldest entry
    size_t m_historyCount{0}; // number of valid entries [0, HISTORY_CAP]
    int    m_historyCursor{-1}; // -1 = not browsing; 0 = newest, count-1 = oldest

    // Maximum output lines kept in the DOM at once
    static constexpr size_t MAX_OUTPUT_LINES = 200;
    size_t m_outputLineCount{0};

    // Pending lines queued by the Logger thread and drained on the main thread
    // to avoid touching RmlUi DOM from background threads.
    static constexpr size_t PENDING_CAP = 512;
    struct PendingLine {
        std::string text;
        const char* cssClass{nullptr};
    };
    // Simple two-mutex ping-pong: Logger writes to m_pendingWrite,
    // main thread swaps to m_pendingRead.
    std::array<PendingLine, PENDING_CAP> m_pendingBuf{};
    size_t m_pendingCount{0};
    SDL_Mutex* m_pendingMtx{nullptr};
};

} // namespace client
