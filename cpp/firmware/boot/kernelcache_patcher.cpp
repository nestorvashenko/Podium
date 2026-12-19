// was KernelcachePatcher.swift (Podium/Emulator/Boot)
#include "kernelcache_patcher.h"

#include "podium_shared.h"

#include <algorithm>

namespace podium {
namespace firmware {

const std::string& KernelcachePatcher::backlight_personality() {
    static const std::string value =
        "<key>AppleCLCD-8930X</key><dict><key>IOClass</key><string>AppleCLCD</string><key>";
    return value;
}

const std::string& KernelcachePatcher::backlight_matching_key() {
    static const std::string value = "BacklightMatching</key>";
    return value;
}

const std::string& KernelcachePatcher::no_backlight_search_key() {
    static const std::string value = "NoBacklightSearch</key>";
    return value;
}

void KernelcachePatcher::skip_backlight_search(std::vector<uint8_t>& macho) {
    const std::string& personality = backlight_personality();
    const std::string original = personality + backlight_matching_key();
    const std::string replacement = personality + no_backlight_search_key();
    // kernelcache patches keep lengths
    if (original.size() != replacement.size()) {
        throw FriendlyError("Podium couldn't prepare the kernel for boot.",
                            "kernelcache patches keep lengths");
    }

    std::vector<uint8_t>::iterator found = std::search(macho.begin(), macho.end(),
                                                       original.begin(), original.end());
    if (found == macho.end()) return; // guard let range ... else { return }
    std::copy(replacement.begin(), replacement.end(), found);
}

} // namespace firmware
} // namespace podium
