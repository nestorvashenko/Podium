#include <cstdio>
#include <exception>
#include <filesystem>
#include <iostream>
#include <string>

#include "app/emulator_core.h"
#include "app/tui.h"
#include "firmware/storage/firmware_library.h"
#include "platform/platform_paths.h"
#include "shared/podium_shared.h"
#include "ui/sdl2_frontend.h"

#ifndef PODIUM_MAIN_NAME
#define PODIUM_MAIN_NAME main
#endif

// SDL2main (static linking on Windows) calls the entry point through the C
// name `SDL_main`; extern "C" avoids C++ mangling.
#if PODIUM_MAIN_NAME == SDL_main && defined(__cplusplus)
extern "C"
#endif
int PODIUM_MAIN_NAME(int argc, char** argv) {
    podium::platform::init(argc, argv);

    podium::ui::Sdl2Frontend::Options options;
    for (int i = 1; i < argc; ++i) {
        std::string argument = argv[i];
        if (argument == "--ipsw" && i + 1 < argc) options.ipsw = argv[++i];
        else if (argument == "--font" && i + 1 < argc) options.font = argv[++i];
        else if (argument == "--fullscreen") options.fullscreen = true;
        else if (argument == "--tui") options.use_tui = true;
        else if (argument == "--renderer" && i + 1 < argc) options.renderer = argv[++i];
        else if (argument == "--no-iphone") options.iphone_style = false;
        else if (argument == "--version") {
            std::cout << "Podium 0.1.0 (portable C++ port)\n";
            return 0;
        } else if (argument == "--help") {
            std::cout << "Usage: podium [--ipsw <file>] [--font <file>] [--fullscreen] [--renderer d3d11|opengles2] [--tui] [--no-iphone]\n"
                         "Drag an IPSW onto the window, or pass --ipsw to boot one at startup.\n"
                         "--tui prints a plain-text status/log stream to stdout instead of opening a window.\n";
            return 0;
        } else {
            std::cerr << "Unknown argument: " << argument << " (try --help)\n";
            return 2;
        }
    }

    podium::set_log_callback([](podium::LogCategory category, const std::string& message) {
        const char* prefix = "ui";
        if (category == podium::LogCategory::Firmware) prefix = "fw";
        else if (category == podium::LogCategory::Emulator) prefix = "emu";
        std::cerr << '[' << prefix << "] " << message << '\n';
    });

    podium::firmware::FirmwareLibrary library;
    if (!options.ipsw.empty()) {
        try {
            auto firmware = library.import_firmware(options.ipsw);
            library.set_active(firmware);
            options.ipsw = library.file_path(firmware);
        } catch (const std::exception& error) {
            std::cerr << "Could not import " << options.ipsw << ": " << error.what() << '\n';
            options.ipsw.clear();
        }
    }
    podium::app::EmulatorCore core;
    core.set_firmware_library(&library);
    if (options.use_tui) return podium::app::run_tui(core, std::cout, options.ipsw);
    podium::ui::Sdl2Frontend frontend(core, library, std::move(options));
    return frontend.run();
}
