#include "Lapis/Core/Memory.h"

#include <filesystem>

#if defined(_WIN32)
    #ifndef WIN32_LEAN_AND_MEAN
        #define WIN32_LEAN_AND_MEAN
    #endif
    #ifndef NOMINMAX
        #define NOMINMAX
    #endif
    #include <windows.h>
#else
    #include <dlfcn.h>
#endif

namespace Lapis {

bool SharedLibrary::Open(const std::string& path, bool global) {
    Close();
#if defined(_WIN32)
    (void)global;
    m_Handle = reinterpret_cast<void*>(LoadLibraryW(std::filesystem::path(path).wstring().c_str()));
#else
    m_Handle = dlopen(path.c_str(), RTLD_NOW | (global ? RTLD_GLOBAL : RTLD_LOCAL));
#endif
    return m_Handle != nullptr;
}

void SharedLibrary::Close() noexcept {
    if (!m_Handle) return;
#if defined(_WIN32)
    FreeLibrary(reinterpret_cast<HMODULE>(m_Handle));
#else
    dlclose(m_Handle);
#endif
    m_Handle = nullptr;
}

void* SharedLibrary::Symbol(const char* name) const {
    if (!m_Handle) return nullptr;
#if defined(_WIN32)
    return reinterpret_cast<void*>(GetProcAddress(reinterpret_cast<HMODULE>(m_Handle), name));
#else
    return dlsym(m_Handle, name);
#endif
}

} // namespace Lapis
