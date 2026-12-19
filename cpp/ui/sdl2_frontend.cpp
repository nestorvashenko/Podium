#include "sdl2_frontend.h"

#include <SDL.h>

#ifndef PODIUM_HAVE_SDL_TTF
#define PODIUM_HAVE_SDL_TTF 0
#endif

#if PODIUM_HAVE_SDL_TTF
#include <SDL_ttf.h>
#else
struct TTF_Font {};
inline int TTF_Init() { return 0; }
inline void TTF_Quit() {}
inline TTF_Font* TTF_OpenFont(const char*, int) { return nullptr; }
inline void TTF_CloseFont(TTF_Font*) {}
inline SDL_Surface* TTF_RenderUTF8_Blended(TTF_Font*, const char*, SDL_Color) { return nullptr; }
inline int TTF_SizeUTF8(TTF_Font*, const char*, int* width, int* height) { if (width) *width = 0; if (height) *height = 0; return 0; }

namespace {

// Built-in 5x7 bitmap font (used when SDL2_ttf is unavailable — typically
// the Windows build).  Each glyph is 5 columns, each column a byte whose
// bit 0 is the topmost pixel.  ASCII 32..126.
const uint8_t kBitmapFont[96][5] = {
    /*32 ' '*/ {0x00, 0x00, 0x00, 0x00, 0x00},
    /*33 '!'*/ {0x00, 0x00, 0x4F, 0x00, 0x00},
    /*34 '"'*/ {0x00, 0x07, 0x00, 0x07, 0x00},
    /*35 '#'*/ {0x14, 0x7F, 0x14, 0x7F, 0x14},
    /*36 '$'*/ {0x24, 0x2A, 0x7F, 0x2A, 0x12},
    /*37 '%'*/ {0x23, 0x13, 0x08, 0x64, 0x62},
    /*38 '&'*/ {0x36, 0x49, 0x55, 0x22, 0x50},
    /*39 '''*/ {0x00, 0x05, 0x03, 0x00, 0x00},
    /*40 '('*/ {0x00, 0x1C, 0x22, 0x41, 0x00},
    /*41 ')'*/ {0x00, 0x41, 0x22, 0x1C, 0x00},
    /*42 '*'*/ {0x14, 0x08, 0x3E, 0x08, 0x14},
    /*43 '+'*/ {0x08, 0x08, 0x3E, 0x08, 0x08},
    /*44 ','*/ {0x00, 0x50, 0x30, 0x00, 0x00},
    /*45 '-'*/ {0x08, 0x08, 0x08, 0x08, 0x08},
    /*46 '.'*/ {0x00, 0x60, 0x60, 0x00, 0x00},
    /*47 '/'*/ {0x20, 0x10, 0x08, 0x04, 0x02},
    /*48 '0'*/ {0x3E, 0x51, 0x49, 0x45, 0x3E},
    /*49 '1'*/ {0x00, 0x42, 0x7F, 0x40, 0x00},
    /*50 '2'*/ {0x42, 0x61, 0x51, 0x49, 0x46},
    /*51 '3'*/ {0x21, 0x41, 0x45, 0x4B, 0x31},
    /*52 '4'*/ {0x18, 0x14, 0x12, 0x7F, 0x10},
    /*53 '5'*/ {0x27, 0x45, 0x45, 0x45, 0x39},
    /*54 '6'*/ {0x3C, 0x4A, 0x49, 0x49, 0x30},
    /*55 '7'*/ {0x01, 0x71, 0x09, 0x05, 0x03},
    /*56 '8'*/ {0x36, 0x49, 0x49, 0x49, 0x36},
    /*57 '9'*/ {0x06, 0x49, 0x49, 0x29, 0x1E},
    /*58 ':'*/ {0x36, 0x36, 0x00, 0x00, 0x00},
    /*59 ';'*/ {0x56, 0x36, 0x00, 0x00, 0x00},
    /*60 '<'*/ {0x08, 0x14, 0x22, 0x41, 0x00},
    /*61 '='*/ {0x14, 0x14, 0x14, 0x14, 0x14},
    /*62 '>'*/ {0x00, 0x41, 0x22, 0x14, 0x08},
    /*63 '?'*/ {0x02, 0x01, 0x51, 0x09, 0x06},
    /*64 '@'*/ {0x32, 0x49, 0x79, 0x41, 0x3E},
    /*65 'A'*/ {0x7E, 0x11, 0x11, 0x11, 0x7E},
    /*66 'B'*/ {0x7F, 0x49, 0x49, 0x49, 0x36},
    /*67 'C'*/ {0x3E, 0x41, 0x41, 0x41, 0x22},
    /*68 'D'*/ {0x7F, 0x41, 0x41, 0x22, 0x1C},
    /*69 'E'*/ {0x7F, 0x49, 0x49, 0x49, 0x41},
    /*70 'F'*/ {0x7F, 0x09, 0x09, 0x09, 0x01},
    /*71 'G'*/ {0x3E, 0x41, 0x49, 0x49, 0x7A},
    /*72 'H'*/ {0x7F, 0x08, 0x08, 0x08, 0x7F},
    /*73 'I'*/ {0x00, 0x41, 0x7F, 0x41, 0x00},
    /*74 'J'*/ {0x20, 0x40, 0x41, 0x3F, 0x01},
    /*75 'K'*/ {0x7F, 0x08, 0x14, 0x22, 0x41},
    /*76 'L'*/ {0x7F, 0x40, 0x40, 0x40, 0x40},
    /*77 'M'*/ {0x7F, 0x02, 0x0C, 0x02, 0x7F},
    /*78 'N'*/ {0x7F, 0x04, 0x08, 0x10, 0x7F},
    /*79 'O'*/ {0x3E, 0x41, 0x41, 0x41, 0x3E},
    /*80 'P'*/ {0x7F, 0x09, 0x09, 0x09, 0x06},
    /*81 'Q'*/ {0x3E, 0x41, 0x51, 0x21, 0x5E},
    /*82 'R'*/ {0x7F, 0x09, 0x19, 0x29, 0x46},
    /*83 'S'*/ {0x46, 0x49, 0x49, 0x49, 0x31},
    /*84 'T'*/ {0x01, 0x01, 0x7F, 0x01, 0x01},
    /*85 'U'*/ {0x3F, 0x40, 0x40, 0x40, 0x3F},
    /*86 'V'*/ {0x1F, 0x20, 0x40, 0x20, 0x1F},
    /*87 'W'*/ {0x3F, 0x40, 0x38, 0x40, 0x3F},
    /*88 'X'*/ {0x63, 0x14, 0x08, 0x14, 0x63},
    /*89 'Y'*/ {0x07, 0x08, 0x70, 0x08, 0x07},
    /*90 'Z'*/ {0x61, 0x51, 0x49, 0x45, 0x43},
    /*91 '['*/ {0x00, 0x7F, 0x41, 0x41, 0x00},
    /*92 '\\'*/ {0x02, 0x04, 0x08, 0x10, 0x20},
    /*93 ']'*/ {0x00, 0x41, 0x41, 0x7F, 0x00},
    /*94 '^'*/ {0x04, 0x02, 0x01, 0x02, 0x04},
    /*95 '_'*/ {0x40, 0x40, 0x40, 0x40, 0x40},
    /*96 '`'*/ {0x00, 0x01, 0x02, 0x04, 0x00},
    /*97 'a'*/ {0x20, 0x54, 0x54, 0x54, 0x78},
    /*98 'b'*/ {0x7F, 0x48, 0x44, 0x44, 0x38},
    /*99 'c'*/ {0x38, 0x44, 0x44, 0x44, 0x20},
    /*100 'd'*/ {0x38, 0x44, 0x44, 0x48, 0x7F},
    /*101 'e'*/ {0x38, 0x54, 0x54, 0x54, 0x18},
    /*102 'f'*/ {0x08, 0x7E, 0x09, 0x01, 0x02},
    /*103 'g'*/ {0x0C, 0x52, 0x52, 0x52, 0x3E},
    /*104 'h'*/ {0x7F, 0x08, 0x04, 0x04, 0x78},
    /*105 'i'*/ {0x00, 0x44, 0x7D, 0x40, 0x00},
    /*106 'j'*/ {0x20, 0x40, 0x44, 0x3D, 0x00},
    /*107 'k'*/ {0x7F, 0x10, 0x28, 0x44, 0x00},
    /*108 'l'*/ {0x00, 0x41, 0x7F, 0x40, 0x00},
    /*109 'm'*/ {0x7C, 0x04, 0x18, 0x04, 0x78},
    /*110 'n'*/ {0x7C, 0x08, 0x04, 0x04, 0x78},
    /*111 'o'*/ {0x38, 0x44, 0x44, 0x44, 0x38},
    /*112 'p'*/ {0x7C, 0x14, 0x14, 0x14, 0x08},
    /*113 'q'*/ {0x08, 0x14, 0x14, 0x18, 0x7C},
    /*114 'r'*/ {0x7C, 0x08, 0x04, 0x04, 0x08},
    /*115 's'*/ {0x48, 0x54, 0x54, 0x54, 0x20},
    /*116 't'*/ {0x04, 0x3F, 0x44, 0x40, 0x20},
    /*117 'u'*/ {0x3C, 0x40, 0x40, 0x20, 0x7C},
    /*118 'v'*/ {0x1C, 0x20, 0x40, 0x20, 0x1C},
    /*119 'w'*/ {0x3C, 0x40, 0x30, 0x40, 0x3C},
    /*120 'x'*/ {0x44, 0x28, 0x10, 0x28, 0x44},
    /*121 'y'*/ {0x0C, 0x50, 0x50, 0x50, 0x3C},
    /*122 'z'*/ {0x44, 0x64, 0x54, 0x4C, 0x44},
    /*123 '{'*/ {0x00, 0x08, 0x36, 0x41, 0x00},
    /*124 '|'*/ {0x00, 0x00, 0x7F, 0x00, 0x00},
    /*125 '}'*/ {0x00, 0x41, 0x36, 0x08, 0x00},
    /*126 '~'*/ {0x08, 0x04, 0x08, 0x10, 0x08},
};

} // namespace
#endif

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstring>

#include "app/emulator_core.h"
#include "firmware/storage/firmware_library.h"
#include "platform/platform_paths.h"

namespace podium {
namespace ui {

namespace {

constexpr int kWindowWidth = 1200;
constexpr int kWindowHeight = 1000;
constexpr int kPanelWidth = 340;
constexpr int kFrameTop = 88;
constexpr int kFrameBottomMargin = 96;
constexpr int kFrameGap = 12;

struct Color {
    uint8_t r, g, b, a = 255;
};

const Color kBackground{0x14, 0x18, 0x20};
const Color kPanel{0x1d, 0x23, 0x2e};
const Color kText{0xe8, 0xee, 0xf8};
const Color kMuted{0x9a, 0xa7, 0xbd};
const Color kAccent{0x4b, 0x9b, 0xff};
const Color kDanger{0xe8, 0x6a, 0x6a};

SDL_Color to_sdl(const Color& color) {
    return SDL_Color{color.r, color.g, color.b, color.a};
}

std::filesystem::path find_font(const std::filesystem::path& override_path) {
    if (!override_path.empty() && std::filesystem::exists(override_path)) return override_path;
    std::vector<std::filesystem::path> candidates = {
        platform::resources_directory() / "DejaVuSans.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/Library/Fonts/Arial Unicode.ttf",
        "/System/Library/Fonts/Supplemental/Arial.ttf",
        "C:/Windows/Fonts/arial.ttf",
    };
    for (const auto& path : candidates) {
        if (std::filesystem::exists(path)) return path;
    }
    return {};
}

} // namespace

struct Sdl2Frontend::Impl {
    app::EmulatorCore& core;
    firmware::FirmwareLibrary* library = nullptr;
    Options options;

    SDL_Window* window = nullptr;
    SDL_Renderer* renderer = nullptr;
    SDL_Texture* frame_texture = nullptr;
    TTF_Font* font = nullptr;
    TTF_Font* small_font = nullptr;
    bool running = false;
    bool touched = false;
    bool buttons[4] = {}; // power on, power off, import, quit
    std::string notice;
    std::chrono::steady_clock::time_point last_poll;
    std::array<uint8_t, 640 * 960 * 4> frame_buffer{};

    Impl(app::EmulatorCore& core_ref, Options opts)
        : core(core_ref), options(std::move(opts)) {}

    ~Impl() {
        if (frame_texture) SDL_DestroyTexture(frame_texture);
        if (small_font) TTF_CloseFont(small_font);
        if (font) TTF_CloseFont(font);
        if (renderer) SDL_DestroyRenderer(renderer);
        if (window) SDL_DestroyWindow(window);
        TTF_Quit();
        SDL_Quit();
    }

    bool init() {
        if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS) != 0) {
            notice = std::string("SDL init failed: ") + SDL_GetError();
            std::fprintf(stderr, "[ui] %s\n", notice.c_str());
            return false;
        }
        if (!options.renderer.empty()) {
            // On Windows, direct3d11 is the native choice; opengles2 needs
            // an ANGLE install (set SDL_GL_CONTEXT_EGL_LIBRARY /
            // SDL_EGL_PLATFORM=win32 or point SDL_VIDEO_EGL_LIBRARY).
            if (options.renderer == "d3d11" || options.renderer == "direct3d11")
                SDL_SetHint(SDL_HINT_RENDER_DRIVER, "direct3d11");
            else if (options.renderer == "opengles2")
                SDL_SetHint(SDL_HINT_RENDER_DRIVER, "opengles2");
            else if (options.renderer == "vulkan") {
                // Not supported by SDL2 itself; on Windows use the Vulkan
                // SDL driver "vulkan" requires SDL_VIDEODRIVER=vulkan + a
                // Vulkan device — we accept the name for future use and
                // otherwise just fall back to the platform default.
                SDL_SetHint(SDL_HINT_VIDEODRIVER, "vulkan");
            }
        }
        Uint32 flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
        if (options.fullscreen) flags |= SDL_WINDOW_FULLSCREEN_DESKTOP;
        const int width = options.iphone_style ? 640 : kWindowWidth;
        const int height = options.iphone_style ? 960 : kWindowHeight;
        window = SDL_CreateWindow("Podium — iPod touch emulator", SDL_WINDOWPOS_CENTERED,
                                  SDL_WINDOWPOS_CENTERED, width, height, flags);
        if (!window) {
            notice = std::string("SDL window failed: ") + SDL_GetError();
            std::fprintf(stderr, "[ui] %s\n", notice.c_str());
            return false;
        }
        SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "linear");
        renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
        if (!renderer) renderer = SDL_CreateRenderer(window, -1, SDL_RENDERER_SOFTWARE);
        if (!renderer) {
            notice = std::string("SDL renderer failed: ") + SDL_GetError();
            return false;
        }
        // Guest frames are stored as BGRA bytes in increasing address order.
        frame_texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_BGRA8888,
                                          SDL_TEXTUREACCESS_STREAMING, 640, 960);
        TTF_Init();
        auto font_path = find_font(options.font);
        if (!font_path.empty()) {
            font = TTF_OpenFont(font_path.string().c_str(), 19);
            small_font = TTF_OpenFont(font_path.string().c_str(), 15);
        }
        running = true;
        return true;
    }

    SDL_Rect frame_rect() const {
        int window_w, window_h;
        SDL_GetWindowSize(window, &window_w, &window_h);
        int available_w = std::max(200, window_w - kPanelWidth - kFrameGap * 3);
        int available_h = std::max(200, window_h - kFrameTop - kFrameBottomMargin);
        int width = std::min(available_w, static_cast<int>(available_h * 2.0 / 3.0));
        int height = static_cast<int>(width * 3.0 / 2.0);
        return SDL_Rect{kPanelWidth + kFrameGap * 2 + (available_w - width) / 2,
                        kFrameTop + (available_h - height) / 2, width, height};
    }

    struct ButtonSpec {
        const char* label;
        int y;
        int height = 44;
    };
    std::array<ButtonSpec, 4> button_specs() const {
        return {{
            {"Power On", 128}, {"Power Off", 182}, {"Import IPSW…", 236}, {"Quit", kWindowHeight - 60},
        }};
    }

    SDL_Rect button_rect(size_t index) const {
        auto specs = button_specs();
        return SDL_Rect{20, specs[index].y, kPanelWidth - 40, specs[index].height};
    }

    void fill_rect(const SDL_Rect& rect, const Color& color) const {
        SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
        SDL_RenderFillRect(renderer, &rect);
    }

    void text(int x, int y, const std::string& value, const Color& color, bool small = false) const {
        TTF_Font* selected = small ? small_font : font;
        if (value.empty()) return;
        if (!selected) {
            // Built-in 5x7 fallback (no SDL2_ttf).
#if !PODIUM_HAVE_SDL_TTF
            draw_bitmap_text(renderer, color, x, y, value);
#else
            (void)0;
#endif
            return;
        }
        SDL_Surface* surface = TTF_RenderUTF8_Blended(selected, value.c_str(), to_sdl(color));
        if (!surface) return;
        SDL_Texture* texture = SDL_CreateTextureFromSurface(renderer, surface);
        SDL_Rect dst{x, y, surface->w, surface->h};
        SDL_RenderCopy(renderer, texture, nullptr, &dst);
        SDL_DestroyTexture(texture);
        SDL_FreeSurface(surface);
    }

#if !PODIUM_HAVE_SDL_TTF
    void draw_bitmap_glyph(SDL_Renderer* renderer, const Color& color, int x, int y,
                           const uint8_t glyph[5]) const {
        SDL_SetRenderDrawColor(renderer, color.r, color.g, color.b, color.a);
        for (int col = 0; col < 5; ++col)
            for (int row = 0; row < 7; ++row)
                if ((glyph[col] >> row) & 1u)
                    SDL_RenderDrawPoint(renderer, x + col, y + row);
    }

    void draw_bitmap_text(SDL_Renderer* r, const Color& color, int x, int y,
                          const std::string& value) const {
        for (char c : value) {
            int code = static_cast<int>(static_cast<unsigned char>(c));
            if (code < 32 || code > 126) continue;
            draw_bitmap_glyph(r, color, x, y, kBitmapFont[code - 32]);
            x += 6;
        }
    }
#endif

    void draw_button(size_t index, bool enabled = true) {
        auto specs = button_specs();
        auto rect = button_rect(index);
        Color color = enabled ? (buttons[index] ? kAccent : kPanel) : kPanel;
        fill_rect(rect, color);
        SDL_SetRenderDrawColor(renderer, kMuted.r, kMuted.g, kMuted.b, 255);
        SDL_RenderDrawRect(renderer, &rect);
        int text_width = 0;
        if (font) TTF_SizeUTF8(font, specs[index].label, &text_width, nullptr);
        text(rect.x + (rect.w - text_width) / 2, rect.y + 11, specs[index].label,
             enabled ? kText : kMuted);
    }

    void render_iphone() {
        int window_w = 640, window_h = 960;
        SDL_GetWindowSize(window, &window_w, &window_h);
        fill_rect(SDL_Rect{0, 0, window_w, window_h}, kBackground);

        const int status_h = 24;
        const int control_h = 56;
        SDL_Rect frame_rect{6, status_h, window_w - 12, window_h - status_h - control_h};
        auto snapshot = core.snapshot();

        if (snapshot.status.is_active()) {
            core.copy_frame(frame_buffer.data(), frame_buffer.size());
            SDL_UpdateTexture(frame_texture, nullptr, frame_buffer.data(), 640 * 4);
            SDL_RenderCopy(renderer, frame_texture, nullptr, &frame_rect);
        } else {
            // iOS-like boot placeholder: dark background, apple-ish glyph.
            fill_rect(frame_rect, Color{0x0B, 0x0B, 0x0D});
            text(frame_rect.x + frame_rect.w / 2 - 30, frame_rect.y + frame_rect.h / 2 - 40,
                 "[Apple]", kText, true);
            text(frame_rect.x + frame_rect.w / 2 - 55, frame_rect.y + frame_rect.h / 2 - 20,
                 snapshot.status.label(), kMuted, true);
        }
        SDL_SetRenderDrawColor(renderer, kMuted.r, kMuted.g, kMuted.b, 255);
        SDL_RenderDrawRect(renderer, &frame_rect);

        // iOS-like status bar.
        text(12, 4, "9:41", kText, true);
        fill_rect(SDL_Rect{window_w - 54, 7, 30, 12}, kText);
        fill_rect(SDL_Rect{window_w - 23, 10, 3, 6}, kText);

        // Boot progress / status line.
        if (snapshot.boot_stage.kind != app::BootStageKind::None) {
            text(12, window_h - 52, phase_text(snapshot), kMuted, true);
            SDL_Rect bar{12, window_h - 32, window_w - 24, 6};
            fill_rect(bar, kPanel);
            SDL_Rect progress = bar;
            progress.w = static_cast<int>(bar.w * std::clamp(snapshot.boot_stage.fraction, 0.0, 1.0));
            fill_rect(progress, kAccent);
        } else {
            text(12, window_h - 44, notice.empty() ? snapshot.status.label() : notice, kMuted, true);
        }
        SDL_RenderPresent(renderer);
    }

    std::string phase_text(const app::EmulatorCore::Snapshot& snapshot) const {
        switch (snapshot.boot_stage.kind) {
            case app::BootStageKind::PreparingFilesystem:
                return "Preparing filesystem " + snapshot.boot_stage.phase_label + "…";
            case app::BootStageKind::LoadingKernel: return "Loading kernel…";
            case app::BootStageKind::Booting: return "Booting iOS…";
            case app::BootStageKind::Running: return "Lock screen up";
            case app::BootStageKind::None: break;
        }
        return "";
    }

    void render() {
        if (options.iphone_style) { render_iphone(); return; }
        fill_rect(SDL_Rect{0, 0, kWindowWidth, kWindowHeight}, kBackground);
        fill_rect(SDL_Rect{0, 0, kPanelWidth, kWindowHeight}, kPanel);

        text(20, 20, "PODIUM", kAccent);
        text(20, 50, "iPod touch 4 · iOS 6.1.6", kMuted, true);

        auto snapshot = core.snapshot();
        text(20, 80, std::string("Status: ") + snapshot.status.label(), kText, true);
        if (!snapshot.status.detail.empty()) text(20, 100, snapshot.status.detail, kDanger, true);

        draw_button(0);
        draw_button(1);
        draw_button(2);
        draw_button(3);

        std::string boot_label;
        switch (snapshot.boot_stage.kind) {
            case app::BootStageKind::PreparingFilesystem:
                boot_label = "Preparing filesystem: " + snapshot.boot_stage.phase_label;
                break;
            case app::BootStageKind::LoadingKernel: boot_label = "Loading kernel…"; break;
            case app::BootStageKind::Booting: boot_label = "Booting iOS…"; break;
            case app::BootStageKind::Running: boot_label = "Lock screen up"; break;
            case app::BootStageKind::None: break;
        }
        if (!boot_label.empty()) {
            text(20, 300, boot_label, kText, true);
            SDL_Rect bar{20, 324, kPanelWidth - 40, 8};
            fill_rect(bar, kMuted);
            SDL_Rect progress = bar;
            progress.w = static_cast<int>(bar.w * std::clamp(snapshot.boot_stage.fraction, 0.0, 1.0));
            fill_rect(progress, kAccent);
        }
        text(20, 350, "Guest IPS: " + std::to_string(static_cast<uint64_t>(snapshot.instructions_per_second)),
             kMuted, true);
        text(20, 370, snapshot.jit_available ? "JIT: available" : "JIT: interpreter", kMuted, true);
        if (!snapshot.active_firmware_name.empty())
            text(20, 392, snapshot.active_firmware_name, kMuted, true);

        text(20, 425, "Log", kAccent, true);
        int y = 448;
        size_t count = std::min<size_t>(8, snapshot.log.size());
        for (size_t i = snapshot.log.size() - count; i < snapshot.log.size(); ++i) {
            const auto& entry = snapshot.log[i];
            text(20, y, entry.time + " " + entry.message, kMuted, true);
            y += 20;
        }
        if (!notice.empty()) text(20, y + 10, notice, kDanger, true);

        // Guest display.
        auto rect = frame_rect();
        SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255);
        SDL_RenderFillRect(renderer, &rect);
        if (snapshot.status.is_active()) {
            core.copy_frame(frame_buffer.data(), frame_buffer.size());
            SDL_UpdateTexture(frame_texture, nullptr, frame_buffer.data(), 640 * 4);
            SDL_RenderCopy(renderer, frame_texture, nullptr, &rect);
        } else {
            text(rect.x + 20, rect.y + 20, "No guest display — import an IPSW and press Power On",
                 kMuted, true);
        }
        SDL_SetRenderDrawColor(renderer, kMuted.r, kMuted.g, kMuted.b, 255);
        SDL_RenderDrawRect(renderer, &rect);
        text(rect.x, rect.y + rect.h + 8, "Drag an IPSW onto the window to import and boot it", kMuted, true);
        SDL_RenderPresent(renderer);
    }

    void import_ipsw(const std::filesystem::path& path) {
        if (!library) { notice = "Firmware library is unavailable"; return; }
        try {
            auto firmware = library->import_firmware(path);
            library->set_active(firmware);
            options.ipsw = library->file_path(firmware);
            notice = "Imported " + firmware.display_name();
        } catch (const std::exception& error) {
            notice = std::string("Import failed: ") + error.what();
        }
    }

    void handle_click(int x, int y) {
        if (options.iphone_style) {
            int window_w = 640, window_h = 960;
            SDL_GetWindowSize(window, &window_w, &window_h);
            if (y >= window_h - 56) {
                std::string error;
                if (core.is_powered_on()) core.power_off();
                else {
                    std::filesystem::path selected = options.ipsw;
                    if (library && library->active_firmware())
                        selected = library->file_path(*library->active_firmware());
                    if (!selected.empty()) core.power_on(selected, &error);
                    else notice = "Import an IPSW first";
                }
                if (!error.empty()) notice = error;
                return;
            }
            SDL_Rect display{6, 24, window_w - 12, window_h - 24 - 56};
            if (core.is_powered_on() && x >= display.x && x < display.x + display.w &&
                y >= display.y && y < display.y + display.h) {
                double guest_x = static_cast<double>(x - display.x) * 640.0 / display.w;
                double guest_y = static_cast<double>(y - display.y) * 960.0 / display.h;
                core.send_input(emulator::InputEvent::touch(emulator::TouchPhase::Began,
                    emulator::TouchPoint{guest_x, guest_y, 0}));
                touched = true;
            }
            return;
        }
        for (size_t i = 0; i < 4; ++i) {
            auto rect = button_rect(i);
            if (x >= rect.x && x < rect.x + rect.w && y >= rect.y && y < rect.y + rect.h) {
                switch (i) {
                    case 0: {
                        std::string error;
                        std::filesystem::path selected = options.ipsw;
                        if (library && library->active_firmware())
                            selected = library->file_path(*library->active_firmware());
                        if (!selected.empty()) {
                            if (!core.power_on(selected, &error)) notice = error;
                        } else {
                            notice = "Import an IPSW first (drag it onto the window)";
                        }
                        break;
                    }
                    case 1: core.power_off(); break;
                    case 2:
                        if (!options.ipsw.empty()) import_ipsw(options.ipsw);
                        else notice = "Drag an IPSW onto the window to import it";
                        break;
                    case 3: running = false; break;
                }
                return;
            }
        }
        auto rect = frame_rect();
        if (!core.is_powered_on() || x < rect.x || x >= rect.x + rect.w || y < rect.y || y >= rect.y + rect.h)
            return;
        double guest_x = static_cast<double>(x - rect.x) * 640.0 / rect.w;
        double guest_y = static_cast<double>(y - rect.y) * 960.0 / rect.h;
        core.send_input(emulator::InputEvent::touch(emulator::TouchPhase::Began,
                                                     emulator::TouchPoint{guest_x, guest_y, 0}));
        touched = true;
    }

    void handle_motion(int x, int y) {
        if (!touched) return;
        if (options.iphone_style) {
            int window_w = 640, window_h = 960;
            SDL_GetWindowSize(window, &window_w, &window_h);
            SDL_Rect display{6, 24, window_w - 12, window_h - 24 - 56};
            double guest_x = static_cast<double>(x - display.x) * 640.0 / display.w;
            double guest_y = static_cast<double>(y - display.y) * 960.0 / display.h;
            core.send_input(emulator::InputEvent::touch(emulator::TouchPhase::Moved,
                emulator::TouchPoint{std::clamp(guest_x, 0.0, 639.0),
                                     std::clamp(guest_y, 0.0, 959.0), 0}));
            return;
        }
        auto rect = frame_rect();
        double guest_x = static_cast<double>(x - rect.x) * 640.0 / rect.w;
        double guest_y = static_cast<double>(y - rect.y) * 960.0 / rect.h;
        guest_x = std::clamp(guest_x, 0.0, 639.0);
        guest_y = std::clamp(guest_y, 0.0, 959.0);
        core.send_input(emulator::InputEvent::touch(emulator::TouchPhase::Moved,
                                                     emulator::TouchPoint{guest_x, guest_y, 0}));
    }

    void handle_events() {
        SDL_Event event;
        while (SDL_PollEvent(&event)) {
            switch (event.type) {
                case SDL_QUIT: running = false; break;
                case SDL_MOUSEBUTTONDOWN: {
                    if (event.button.button == SDL_BUTTON_LEFT) handle_click(event.button.x, event.button.y);
                    break;
                }
                case SDL_MOUSEBUTTONUP: {
                    if (event.button.button == SDL_BUTTON_LEFT && touched) {
                        if (options.iphone_style) {
                            int window_w = 640, window_h = 960;
                            SDL_GetWindowSize(window, &window_w, &window_h);
                            SDL_Rect display{6, 24, window_w - 12, window_h - 24 - 56};
                            double gx = static_cast<double>(event.button.x - display.x) * 640.0 / display.w;
                            double gy = static_cast<double>(event.button.y - display.y) * 960.0 / display.h;
                            core.send_input(emulator::InputEvent::touch(emulator::TouchPhase::Ended,
                                emulator::TouchPoint{std::clamp(gx, 0.0, 639.0),
                                                     std::clamp(gy, 0.0, 959.0), 0}));
                            touched = false;
                            break;
                        }
                        auto rect = frame_rect();
                        double guest_x = static_cast<double>(event.button.x - rect.x) * 640.0 / rect.w;
                        double guest_y = static_cast<double>(event.button.y - rect.y) * 960.0 / rect.h;
                        core.send_input(emulator::InputEvent::touch(emulator::TouchPhase::Ended,
                            emulator::TouchPoint{std::clamp(guest_x, 0.0, 639.0),
                                                 std::clamp(guest_y, 0.0, 959.0), 0}));
                        touched = false;
                    }
                    break;
                }
                case SDL_MOUSEMOTION:
                    handle_motion(event.motion.x, event.motion.y);
                    break;
                case SDL_DROPFILE: {
                    std::string path = event.drop.file ? event.drop.file : "";
                    SDL_free(event.drop.file);
                    if (!path.empty()) import_ipsw(path);
                    break;
                }
                case SDL_KEYDOWN: {
                    bool pressed = true;
                    switch (event.key.keysym.sym) {
                        case SDLK_HOME:
                            core.send_input(emulator::InputEvent::button(emulator::Button::Home, pressed));
                            break;
                        case SDLK_F1:
                            core.send_input(emulator::InputEvent::button(emulator::Button::Power, pressed));
                            break;
                        case SDLK_PAGEUP:
                            core.send_input(emulator::InputEvent::button(emulator::Button::VolumeUp, true));
                            break;
                        case SDLK_PAGEDOWN:
                            core.send_input(emulator::InputEvent::button(emulator::Button::VolumeDown, true));
                            break;
                        default: break;
                    }
                    break;
                }
                case SDL_KEYUP: {
                    switch (event.key.keysym.sym) {
                        case SDLK_HOME:
                            core.send_input(emulator::InputEvent::button(emulator::Button::Home, false));
                            break;
                        case SDLK_F1:
                            core.send_input(emulator::InputEvent::button(emulator::Button::Power, false));
                            break;
                        case SDLK_PAGEUP:
                            core.send_input(emulator::InputEvent::button(emulator::Button::VolumeUp, false));
                            break;
                        case SDLK_PAGEDOWN:
                            core.send_input(emulator::InputEvent::button(emulator::Button::VolumeDown, false));
                            break;
                        default: break;
                    }
                    break;
                }
                default: break;
            }
        }
    }

    int run() {
        if (!init()) return 1;
        last_poll = std::chrono::steady_clock::now();
        if (!options.ipsw.empty()) {
            std::string error;
            if (!core.power_on(options.ipsw, &error)) notice = error;
        }
        while (running) {
            handle_events();
            auto now = std::chrono::steady_clock::now();
            if (now - last_poll > std::chrono::milliseconds(250)) {
                core.poll();
                last_poll = now;
            }
            render();
        }
        core.power_off();
        return 0;
    }
};

Sdl2Frontend::Sdl2Frontend(app::EmulatorCore& core, firmware::FirmwareLibrary& library, Options options)
    : impl_(new Impl(core, std::move(options))) {
    impl_->library = &library;
}

Sdl2Frontend::~Sdl2Frontend() = default;

int Sdl2Frontend::run() { return impl_->run(); }

} // namespace ui
} // namespace podium
