#include "ClientApp.hpp"
#include "core/CrashHandler.hpp"
#include "core/BuildVersion.hpp"
#include <iostream>

int main(int argc, char* argv[]) {
    // 0. Initialize comprehensive Windows crash and minidump handler
    core::CrashHandler::Init();

    std::cout << "==========================================================" << std::endl;
    std::cout << "  Tactical Shooter Client (" << core::version::GetFullString() << ")" << std::endl;
    std::cout << "==========================================================" << std::endl;

    const char* backend = nullptr;
    for (int i = 1; i < argc; ++i) {
        std::string_view arg(argv[i]);
        if (arg == "-dx11" || arg == "--dx11") {
            backend = "dx11";
        } else if (arg == "-dx12" || arg == "--dx12") {
            backend = "dx12";
        } else if (arg == "-vulkan" || arg == "--vulkan" || arg == "-vk") {
            backend = "vulkan";
        } else if ((arg == "-api" || arg == "--api") && i + 1 < argc) {
            backend = argv[++i];
        }
    }

    client::ClientApp app;
    if (!app.Initialize("128-Tick Tactical Shooter", 1920, 1080, backend)) {
        std::cerr << "[Client] Failed to initialize client application!" << std::endl;
        return 1;
    }

    app.Run();
    app.Shutdown();

    return 0;
}
