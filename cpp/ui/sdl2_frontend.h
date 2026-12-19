#ifndef PODIUM_UI_SDL2_FRONTEND_H
#define PODIUM_UI_SDL2_FRONTEND_H

#include <filesystem>
#include <memory>
#include <string>

namespace podium {
namespace app { class EmulatorCore; }
namespace firmware { class FirmwareLibrary; }

namespace ui {

// Cross-platform replacement for the SwiftUI/UIKit/Metal layer.  Uses SDL2
// for the window, input and framebuffer texture, and SDL2_ttf for text.
class Sdl2Frontend {
public:
    struct Options {
        std::filesystem::path ipsw;         // optional: boot this IPSW at startup
        std::filesystem::path font;         // optional: overrides the bundled font search
        std::filesystem::path renderer;     // optional: "d3d11" | "vulkan" | "opengles2" | ""
        bool fullscreen = false;
        bool iphone_style = true;           // phone-shaped window with an iOS-like status bar
        bool use_tui = false;               // debug helper: plain-text TUI instead of a window
    };

    Sdl2Frontend(app::EmulatorCore& core, firmware::FirmwareLibrary& library, Options options);
    ~Sdl2Frontend();

    Sdl2Frontend(const Sdl2Frontend&) = delete;
    Sdl2Frontend& operator=(const Sdl2Frontend&) = delete;

    // Runs the event/render loop until the window is closed.
    int run();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace ui
} // namespace podium

#endif
