// src/client/ClientConsoleOverlay.cpp
//
// In-game developer console overlay backed entirely by RmlUi.
//
// Threading model:
//   Logger::WriteLog runs on any thread (the caller's thread).
//   The log-sink callback enqueues formatted lines into m_pendingBuf under
//   m_pendingMtx.  The main thread drains them in ProcessEvent() (or could
//   be called from a dedicated Update() step).  RmlUi DOM is only ever
//   touched from the main thread.
//
#include "ClientConsoleOverlay.hpp"

#include "core/ConsoleVariables.hpp"
#include "core/Logger.hpp"

#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wconversion"
#pragma GCC diagnostic ignored "-Wsign-conversion"
#pragma GCC diagnostic ignored "-Wshadow"
#pragma GCC diagnostic ignored "-Wunused-parameter"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#include <RmlUi/Core/Elements/ElementFormControlInput.h>
#include <RmlUi/Core/Input.h>
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif

#include <algorithm>
#include <format>
#include <string>

namespace client {

// ─────────────────────────────────────────────────────────────────────────────
// Internal helpers: SDL3 scancode -> Rml::Input::KeyIdentifier
// ─────────────────────────────────────────────────────────────────────────────
namespace {

Rml::Input::KeyIdentifier SDLKeyToRml(SDL_Keycode key) noexcept {
    switch (key) {
        case SDLK_RETURN:    return Rml::Input::KI_RETURN;
        case SDLK_KP_ENTER:  return Rml::Input::KI_NUMPADENTER;
        case SDLK_ESCAPE:    return Rml::Input::KI_ESCAPE;
        case SDLK_BACKSPACE: return Rml::Input::KI_BACK;
        case SDLK_DELETE:    return Rml::Input::KI_DELETE;
        case SDLK_TAB:       return Rml::Input::KI_TAB;
        case SDLK_SPACE:     return Rml::Input::KI_SPACE;
        case SDLK_LEFT:      return Rml::Input::KI_LEFT;
        case SDLK_RIGHT:     return Rml::Input::KI_RIGHT;
        case SDLK_HOME:      return Rml::Input::KI_HOME;
        case SDLK_END:       return Rml::Input::KI_END;
        case SDLK_UP:        return Rml::Input::KI_UP;
        case SDLK_DOWN:      return Rml::Input::KI_DOWN;
        case SDLK_PAGEUP:    return Rml::Input::KI_PRIOR;
        case SDLK_PAGEDOWN:  return Rml::Input::KI_NEXT;
        case SDLK_INSERT:    return Rml::Input::KI_INSERT;

        // Numbers 0-9
        case SDLK_0: return Rml::Input::KI_0;
        case SDLK_1: return Rml::Input::KI_1;
        case SDLK_2: return Rml::Input::KI_2;
        case SDLK_3: return Rml::Input::KI_3;
        case SDLK_4: return Rml::Input::KI_4;
        case SDLK_5: return Rml::Input::KI_5;
        case SDLK_6: return Rml::Input::KI_6;
        case SDLK_7: return Rml::Input::KI_7;
        case SDLK_8: return Rml::Input::KI_8;
        case SDLK_9: return Rml::Input::KI_9;

        // Letters A-Z
        case SDLK_A: return Rml::Input::KI_A;
        case SDLK_B: return Rml::Input::KI_B;
        case SDLK_C: return Rml::Input::KI_C;
        case SDLK_D: return Rml::Input::KI_D;
        case SDLK_E: return Rml::Input::KI_E;
        case SDLK_F: return Rml::Input::KI_F;
        case SDLK_G: return Rml::Input::KI_G;
        case SDLK_H: return Rml::Input::KI_H;
        case SDLK_I: return Rml::Input::KI_I;
        case SDLK_J: return Rml::Input::KI_J;
        case SDLK_K: return Rml::Input::KI_K;
        case SDLK_L: return Rml::Input::KI_L;
        case SDLK_M: return Rml::Input::KI_M;
        case SDLK_N: return Rml::Input::KI_N;
        case SDLK_O: return Rml::Input::KI_O;
        case SDLK_P: return Rml::Input::KI_P;
        case SDLK_Q: return Rml::Input::KI_Q;
        case SDLK_R: return Rml::Input::KI_R;
        case SDLK_S: return Rml::Input::KI_S;
        case SDLK_T: return Rml::Input::KI_T;
        case SDLK_U: return Rml::Input::KI_U;
        case SDLK_V: return Rml::Input::KI_V;
        case SDLK_W: return Rml::Input::KI_W;
        case SDLK_X: return Rml::Input::KI_X;
        case SDLK_Y: return Rml::Input::KI_Y;
        case SDLK_Z: return Rml::Input::KI_Z;

        // Numpad
        case SDLK_KP_0: return Rml::Input::KI_NUMPAD0;
        case SDLK_KP_1: return Rml::Input::KI_NUMPAD1;
        case SDLK_KP_2: return Rml::Input::KI_NUMPAD2;
        case SDLK_KP_3: return Rml::Input::KI_NUMPAD3;
        case SDLK_KP_4: return Rml::Input::KI_NUMPAD4;
        case SDLK_KP_5: return Rml::Input::KI_NUMPAD5;
        case SDLK_KP_6: return Rml::Input::KI_NUMPAD6;
        case SDLK_KP_7: return Rml::Input::KI_NUMPAD7;
        case SDLK_KP_8: return Rml::Input::KI_NUMPAD8;
        case SDLK_KP_9: return Rml::Input::KI_NUMPAD9;
        case SDLK_KP_MULTIPLY: return Rml::Input::KI_MULTIPLY;
        case SDLK_KP_PLUS:     return Rml::Input::KI_ADD;
        case SDLK_KP_MINUS:    return Rml::Input::KI_SUBTRACT;
        case SDLK_KP_PERIOD:   return Rml::Input::KI_DECIMAL;
        case SDLK_KP_DIVIDE:   return Rml::Input::KI_DIVIDE;

        // Modifiers
        case SDLK_LSHIFT: return Rml::Input::KI_LSHIFT;
        case SDLK_RSHIFT: return Rml::Input::KI_RSHIFT;
        case SDLK_LCTRL:  return Rml::Input::KI_LCONTROL;
        case SDLK_RCTRL:  return Rml::Input::KI_RCONTROL;
        case SDLK_LALT:   return Rml::Input::KI_LMENU;
        case SDLK_RALT:   return Rml::Input::KI_RMENU;

        // Punctuation
        case SDLK_SEMICOLON:    return Rml::Input::KI_OEM_1;
        case SDLK_PLUS:         return Rml::Input::KI_OEM_PLUS;
        case SDLK_COMMA:        return Rml::Input::KI_OEM_COMMA;
        case SDLK_MINUS:        return Rml::Input::KI_OEM_MINUS;
        case SDLK_PERIOD:       return Rml::Input::KI_OEM_PERIOD;
        case SDLK_SLASH:        return Rml::Input::KI_OEM_2;
        case SDLK_GRAVE:        return Rml::Input::KI_OEM_3;
        case SDLK_LEFTBRACKET:  return Rml::Input::KI_OEM_4;
        case SDLK_BACKSLASH:    return Rml::Input::KI_OEM_5;
        case SDLK_RIGHTBRACKET: return Rml::Input::KI_OEM_6;
        case SDLK_APOSTROPHE:   return Rml::Input::KI_OEM_7;

        default:             return Rml::Input::KI_UNKNOWN;
    }
}

int SDLModToRml(SDL_Keymod mod) noexcept {
    int rmlMod = 0;
    if (mod & SDL_KMOD_SHIFT) rmlMod |= Rml::Input::KM_SHIFT;
    if (mod & SDL_KMOD_CTRL)  rmlMod |= Rml::Input::KM_CTRL;
    if (mod & SDL_KMOD_ALT)   rmlMod |= Rml::Input::KM_ALT;
    return rmlMod;
}

// Map LogLevel to the CSS class names declared in console.rcss
const char* CssClassForLevel(core::LogLevel level) noexcept {
    switch (level) {
        case core::LogLevel::Trace:
        case core::LogLevel::Debug: return "log-debug";
        case core::LogLevel::Info:  return "log-info";
        case core::LogLevel::Warn:  return "log-warn";
        case core::LogLevel::Error: return "log-error";
        case core::LogLevel::Fatal: return "log-fatal";
    }
    return "log-info";
}

} // anonymous namespace

// ─────────────────────────────────────────────────────────────────────────────
// Lifecycle
// ─────────────────────────────────────────────────────────────────────────────

ClientConsoleOverlay::~ClientConsoleOverlay() noexcept {
    Shutdown();
}

bool ClientConsoleOverlay::Init(Rml::Context* context,
                                SDL_Window* window,
                                const std::string& rmlPath) noexcept {
    if (!context) return false;
    m_context = context;
    m_window  = window;

    // Create the pending-line mutex
    m_pendingMtx = SDL_CreateMutex();
    if (!m_pendingMtx) {
        LOG_ERROR(core::LogCategory::Render,
                  "[ConsoleOverlay] Failed to create pending-line mutex: {}",
                  SDL_GetError());
        return false;
    }

    // Try loading the RML document from the given path and fallbacks
    const std::string fallbacks[] = {
        rmlPath,
        "bin/" + rmlPath,
        "../" + rmlPath,
        "../../" + rmlPath,
    };

    for (const auto& path : fallbacks) {
        m_document = context->LoadDocument(path);
        if (m_document) {
            LOG_INFO(core::LogCategory::Render,
                     "[ConsoleOverlay] Loaded console document: {}", path);
            break;
        }
    }

    if (!m_document) {
        LOG_ERROR(core::LogCategory::Render,
                  "[ConsoleOverlay] Failed to load console.rml from any search path.");
        return false;
    }

    // Locate the text-input element we'll drive programmatically
    Rml::Element* inputRaw = m_document->GetElementById("console-input");
    if (inputRaw) {
        m_inputEl = rmlui_dynamic_cast<Rml::ElementFormControlInput*>(inputRaw);
    }
    if (!m_inputEl) {
        LOG_WARN(core::LogCategory::Render,
                 "[ConsoleOverlay] #console-input element not found or wrong type.");
    }

    // Hidden by default
    m_document->Hide();
    m_open = false;

    // Register the log sink — runs on whatever thread calls WriteLog.
    // The lambda enqueues the already-formatted line (with level/category prefix)
    // into m_pendingBuf under m_pendingMtx.  RmlUi DOM is only touched on
    // the main thread (ProcessEvent drain loop).
    m_logSinkCookie = core::Logger::RegisterLogSink(
        [this](core::LogLevel level, core::LogCategory /*cat*/, std::string_view line) noexcept {
            // Called under g_sinkMutex — keep minimal work here
            if (m_pendingMtx == nullptr) return;
            SDL_LockMutex(m_pendingMtx);
            if (m_pendingCount < PENDING_CAP) {
                m_pendingBuf[m_pendingCount].text = std::string(line);
                m_pendingBuf[m_pendingCount].cssClass = CssClassForLevel(level);
                ++m_pendingCount;
            }
            SDL_UnlockMutex(m_pendingMtx);
        });

    if (m_logSinkCookie == 0) {
        LOG_WARN(core::LogCategory::Render,
                 "[ConsoleOverlay] Could not register log sink (all slots occupied).");
    }

    LOG_INFO(core::LogCategory::Render, "[ConsoleOverlay] Initialized.");
    return true;
}

void ClientConsoleOverlay::Shutdown() noexcept {
    // Unregister the log sink first so no more callbacks fire
    if (m_logSinkCookie != 0) {
        core::Logger::UnregisterLogSink(m_logSinkCookie);
        m_logSinkCookie = 0;
    }

    if (m_open && m_window) {
        SDL_StopTextInput(m_window);
        SDL_SetWindowRelativeMouseMode(m_window, true);
        SDL_HideCursor();
    }

    if (m_document) {
        m_document->Close();
        m_document = nullptr;
    }
    m_inputEl = nullptr;
    m_context = nullptr;
    m_window  = nullptr;
    m_open    = false;

    if (m_pendingMtx) {
        SDL_DestroyMutex(m_pendingMtx);
        m_pendingMtx = nullptr;
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Visibility
// ─────────────────────────────────────────────────────────────────────────────

void ClientConsoleOverlay::Show() noexcept {
    if (!m_document) return;
    m_document->Show(Rml::ModalFlag::None, Rml::FocusFlag::Document);
    m_open = true;

    // Uncapture mouse so OS pointer is visible and free to interact with the UI
    if (m_window) {
        SDL_SetWindowRelativeMouseMode(m_window, false);
        SDL_ShowCursor();
        SDL_StartTextInput(m_window);
    }

    // Immediately focus console input field so typing works right away
    if (m_inputEl) {
        m_inputEl->Focus();
    }

    // Drain any pending lines that arrived while the console was closed
    if (m_pendingMtx) {
        SDL_LockMutex(m_pendingMtx);
        const size_t n = m_pendingCount;
        m_pendingCount = 0;
        SDL_UnlockMutex(m_pendingMtx);
        for (size_t i = 0; i < n; ++i) {
            AppendLine(m_pendingBuf[i].text, m_pendingBuf[i].cssClass);
        }
    }
}

void ClientConsoleOverlay::Hide() noexcept {
    if (!m_document) return;
    if (m_inputEl) {
        m_inputEl->Blur();
    }
    m_document->Hide();
    m_open = false;
    m_historyCursor = -1;

    // Recapture mouse for gameplay and stop text input
    if (m_window) {
        SDL_StopTextInput(m_window);
        SDL_SetWindowRelativeMouseMode(m_window, true);
        SDL_HideCursor();
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// SDL3 event routing
// ─────────────────────────────────────────────────────────────────────────────

bool ClientConsoleOverlay::ProcessEvent(const SDL_Event& event) noexcept {
    // ── Step 1: Check for toggle hotkeys / mouse buttons ───────────────────
    if (event.type == SDL_EVENT_KEY_DOWN && !event.key.repeat) {
        // Grave / Tilde: always toggles console
        if (event.key.scancode == SDL_SCANCODE_GRAVE || event.key.key == SDLK_GRAVE) {
            if (m_open) Hide(); else Show();
            return true; // consumed
        }
        // 'C' button: opens console when closed (when open, 'C' is typed into the input)
        if (!m_open && (event.key.key == SDLK_C || event.key.scancode == SDL_SCANCODE_C)) {
            Show();
            return true; // consumed
        }
    }

    // Mouse middle button: toggles console in both open and closed states
    if (event.type == SDL_EVENT_MOUSE_BUTTON_DOWN) {
        if (event.button.button == SDL_BUTTON_MIDDLE) {
            if (m_open) Hide(); else Show();
            return true; // consumed
        }
    }

    // ── Step 2: Drain pending log lines from the Logger thread ────────────
    if (m_open && m_pendingMtx) {
        size_t n = 0;
        SDL_LockMutex(m_pendingMtx);
        n = m_pendingCount;
        m_pendingCount = 0;
        SDL_UnlockMutex(m_pendingMtx);
        for (size_t i = 0; i < n; ++i) {
            AppendLine(m_pendingBuf[i].text, m_pendingBuf[i].cssClass);
        }
    }

    // ── Step 3: If closed, pass event through to gameplay ─────────────────
    if (!m_open || !m_context || !m_document) return false;

    // ── Step 4: Route events into RmlUi while console is open ────────────
    switch (event.type) {

        case SDL_EVENT_TEXT_INPUT:
            m_context->ProcessTextInput(Rml::String(event.text.text));
            return true;

        case SDL_EVENT_KEY_DOWN: {
            // Escape closes the console cleanly without quitting the application
            if (event.key.key == SDLK_ESCAPE) {
                Hide();
                return true;
            }

            // Intercept Enter, Up, Down ourselves before RmlUi sees them
            if (event.key.key == SDLK_RETURN || event.key.key == SDLK_KP_ENTER) {
                Submit();
                return true;
            }
            if (event.key.key == SDLK_UP) {
                HistoryUp();
                return true;
            }
            if (event.key.key == SDLK_DOWN) {
                HistoryDown();
                return true;
            }

            // Pass all other keys (Backspace, Delete, arrows, alphanumeric, Ctrl+A/C/V/X, etc.)
            const Rml::Input::KeyIdentifier rmlKey = SDLKeyToRml(event.key.key);
            const int rmlMod = SDLModToRml(event.key.mod);
            m_context->ProcessKeyDown(rmlKey, rmlMod);
            return true;
        }

        case SDL_EVENT_KEY_UP: {
            const Rml::Input::KeyIdentifier rmlKey = SDLKeyToRml(event.key.key);
            const int rmlMod = SDLModToRml(event.key.mod);
            m_context->ProcessKeyUp(rmlKey, rmlMod);
            return true;
        }

        // Route mouse events to RmlUi so input focus, caret positioning, text selection,
        // and log scrolling work properly while console is open.
        case SDL_EVENT_MOUSE_MOTION: {
            const int rmlMod = SDLModToRml(SDL_GetModState());
            m_context->ProcessMouseMove(static_cast<int>(event.motion.x), static_cast<int>(event.motion.y), rmlMod);
            return true;
        }

        case SDL_EVENT_MOUSE_BUTTON_DOWN: {
            const int rmlMod = SDLModToRml(SDL_GetModState());
            int rmlBtn = 0;
            if (event.button.button == SDL_BUTTON_RIGHT) rmlBtn = 1;
            m_context->ProcessMouseButtonDown(rmlBtn, rmlMod);
            return true;
        }

        case SDL_EVENT_MOUSE_BUTTON_UP: {
            const int rmlMod = SDLModToRml(SDL_GetModState());
            int rmlBtn = 0;
            if (event.button.button == SDL_BUTTON_RIGHT) rmlBtn = 1;
            m_context->ProcessMouseButtonUp(rmlBtn, rmlMod);
            return true;
        }

        case SDL_EVENT_MOUSE_WHEEL: {
            const int rmlMod = SDLModToRml(SDL_GetModState());
            m_context->ProcessMouseWheel(-event.wheel.y, rmlMod);
            return true;
        }

        case SDL_EVENT_QUIT:
        case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
            return false; // Never swallow application or window close events

        default:
            return true; // Swallow all other events while console is open
    }
}

// ─────────────────────────────────────────────────────────────────────────────
// Submission & history
// ─────────────────────────────────────────────────────────────────────────────

void ClientConsoleOverlay::Submit() noexcept {
    if (!m_inputEl) return;

    Rml::String val = m_inputEl->GetValue();
    // Trim leading/trailing whitespace
    while (!val.empty() && val.front() == ' ') val.erase(val.begin());
    while (!val.empty() && val.back()  == ' ') val.pop_back();

    if (val.empty()) return;

    // Echo the command in green
    AppendLine("> " + val, "log-echo");

    // Push to history ring (newest at index [head+count-1] % CAP)
    if (m_historyCount < HISTORY_CAP) {
        m_history[(m_historyHead + m_historyCount) % HISTORY_CAP] = std::string(val);
        ++m_historyCount;
    } else {
        // Ring is full — overwrite oldest
        m_history[m_historyHead] = std::string(val);
        m_historyHead = (m_historyHead + 1) % HISTORY_CAP;
    }
    m_historyCursor = -1;

    // Clear input field immediately
    m_inputEl->SetValue("");

    // Handle built-in client overlay commands
    if (val == "clear" || val == "cls") {
        ClearOutput();
        return;
    }

    if (val == "quit" || val == "exit") {
        SDL_Event quitEv{};
        quitEv.type = SDL_EVENT_QUIT;
        SDL_PushEvent(&quitEv);
        Hide();
        return;
    }

    // Log and dispatch to CVar/command system
    LOG_INFO(core::LogCategory::Console, "console> {}", std::string(val));
    core::ExecuteCommand(std::string_view(val.data(), val.size()));
}

void ClientConsoleOverlay::HistoryUp() noexcept {
    if (!m_inputEl || m_historyCount == 0) return;

    if (m_historyCursor < 0) {
        m_historyCursor = 0; // start at newest
    } else if (static_cast<size_t>(m_historyCursor + 1) < m_historyCount) {
        ++m_historyCursor; // go towards older
    }

    // newest is at (head + count - 1) % CAP, cursor 0 = newest
    const size_t idx =
        (m_historyHead + m_historyCount - 1 - static_cast<size_t>(m_historyCursor))
        % HISTORY_CAP;

    m_inputEl->SetValue(m_history[idx]);
}

void ClientConsoleOverlay::HistoryDown() noexcept {
    if (!m_inputEl || m_historyCursor < 0) return;

    if (m_historyCursor == 0) {
        m_historyCursor = -1;
        m_inputEl->SetValue("");
        return;
    }

    --m_historyCursor;

    const size_t idx =
        (m_historyHead + m_historyCount - 1 - static_cast<size_t>(m_historyCursor))
        % HISTORY_CAP;

    m_inputEl->SetValue(m_history[idx]);
}

// ─────────────────────────────────────────────────────────────────────────────
// DOM helpers
// ─────────────────────────────────────────────────────────────────────────────

void ClientConsoleOverlay::AppendLine(const Rml::String& text,
                                      const char* cssClass) noexcept {
    if (!m_document) return;

    Rml::Element* output = m_document->GetElementById("console-output");
    if (!output) return;

    // Create <div class="log-info"> … </div>
    Rml::ElementPtr lineEl = m_document->CreateElement("div");
    if (!lineEl) return;

    if (cssClass) {
        lineEl->SetAttribute("class", Rml::String(cssClass));
    }

    // Use text node to preserve special characters (<, >, &, etc.) without XML entity errors
    Rml::ElementPtr textNode = m_document->CreateTextNode(text);
    if (textNode) {
        lineEl->AppendChild(std::move(textNode));
    }

    output->AppendChild(std::move(lineEl));
    ++m_outputLineCount;

    // Trim oldest lines if over the cap
    TrimOutputLines();

    // Auto-scroll to bottom
    output->SetScrollTop(static_cast<float>(output->GetScrollHeight()));
}

void ClientConsoleOverlay::TrimOutputLines() noexcept {
    if (!m_document) return;
    if (m_outputLineCount <= MAX_OUTPUT_LINES) return;

    Rml::Element* output = m_document->GetElementById("console-output");
    if (!output) return;

    const size_t toRemove = m_outputLineCount - MAX_OUTPUT_LINES;
    for (size_t i = 0; i < toRemove; ++i) {
        Rml::Element* first = output->GetChild(0);
        if (!first) break;
        output->RemoveChild(first);
    }
    m_outputLineCount = std::min(m_outputLineCount, MAX_OUTPUT_LINES);
}

void ClientConsoleOverlay::ClearOutput() noexcept {
    if (!m_document) return;
    Rml::Element* output = m_document->GetElementById("console-output");
    if (!output) return;
    while (output->GetNumChildren() > 0) {
        output->RemoveChild(output->GetChild(0));
    }
    m_outputLineCount = 0;
}

} // namespace client
