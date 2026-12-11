#include "Lapis/Platform/Window.h"

#include <cstdlib>
#include <string>

namespace Lapis {

// Default: honour LAPIS_UI_SCALE (useful for testing), otherwise 100%.
float Window::GetContentScale() const {
    if (const char* env = std::getenv("LAPIS_UI_SCALE")) {
        char* end = nullptr;
        const float s = std::strtof(env, &end);
        if (end != env && s >= 0.5f && s <= 4.0f) return s;
    }
    return 1.0f;
}

namespace { std::string s_Clipboard; }
std::string Window::GetClipboardText() const { return s_Clipboard; }
void Window::SetClipboardText(const std::string& text) { s_Clipboard = text; }

} // namespace Lapis
