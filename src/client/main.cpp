#include "ClientApp.hpp"
#include "core/CrashHandler.hpp"
#include <iostream>

int main(int argc, char* argv[]) {
    // 0. Initialize comprehensive Windows crash and minidump handler
    core::CrashHandler::Init();

    (void)argc;
    (void)argv;

    std::cout << "==========================================================" << std::endl;
    std::cout << "  Tactical Shooter Client - 128 Hz Clustered Forward+     " << std::endl;
    std::cout << "==========================================================" << std::endl;

    client::ClientApp app;
    if (!app.Initialize("128-Tick Tactical Shooter", 1920, 1080)) {
        std::cerr << "[Client] Failed to initialize client application!" << std::endl;
        return 1;
    }

    app.Run();
    app.Shutdown();

    return 0;
}
