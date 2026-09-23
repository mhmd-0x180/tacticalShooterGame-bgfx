#include "RmlUiSystemInterface.hpp"

#include <iostream>
#include <SDL3/SDL.h>

namespace client::renderer {

double RmlUiSystemInterface::GetElapsedTime() {
    return static_cast<double>(SDL_GetTicksNS()) * 1e-9;
}

void RmlUiSystemInterface::SetClipboardText(const Rml::String& text) {
    SDL_SetClipboardText(text.c_str());
}

void RmlUiSystemInterface::GetClipboardText(Rml::String& text) {
    char* clipboard = SDL_GetClipboardText();
    if (clipboard) {
        text = clipboard;
        SDL_free(clipboard);
    } else {
        text.clear();
    }
}

bool RmlUiSystemInterface::LogMessage(Rml::Log::Type type, const Rml::String& message) {
    const char* prefix = "[RmlUi]";
    switch (type) {
        case Rml::Log::LT_ERROR:   prefix = "[RmlUi ERROR]"; break;
        case Rml::Log::LT_WARNING: prefix = "[RmlUi WARN]"; break;
        case Rml::Log::LT_INFO:    prefix = "[RmlUi INFO]"; break;
        case Rml::Log::LT_DEBUG:   prefix = "[RmlUi DEBUG]"; break;
        default: break;
    }
    std::cout << prefix << " " << message << std::endl;
    return true;
}

} // namespace client::renderer
