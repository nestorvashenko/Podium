#ifndef PODIUM_APP_TUI_H
#define PODIUM_APP_TUI_H

#include <filesystem>
#include <ostream>

namespace podium {
namespace app {

class EmulatorCore;

// Minimal terminal UI: one status line plus the latest log entries.  Uses
// only plain stdout so it works on any terminal, including when the X
// display is unavailable.  When `ipsw` is non-empty and the core is not
// powered on, it powers the guest on at startup.
int run_tui(EmulatorCore& core, std::ostream& output,
            const std::filesystem::path& ipsw = {});

} // namespace app
} // namespace podium

#endif
