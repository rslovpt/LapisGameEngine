#include "Lapis/Renderer/Material.h"

#include <cctype>

namespace Lapis {

const char* AlphaModeName(AlphaMode mode) {
    switch (mode) {
        case AlphaMode::Masked: return "Masked";
        case AlphaMode::Translucent: return "Translucent";
        default: return "Opaque";
    }
}

AlphaMode ParseAlphaMode(const std::string& name) {
    std::string n;
    for (char c : name) n += (char)std::tolower((unsigned char)c);
    if (n == "masked" || n == "mask") return AlphaMode::Masked;
    if (n == "translucent" || n == "blend") return AlphaMode::Translucent;
    return AlphaMode::Opaque;
}

} // namespace Lapis
