#pragma once
// RAII helpers. Every resource the engine acquires from a C API (files,
// pipes, malloc'd buffers, shared libraries, interpreter states) is owned by
// one of these, so it is released exactly once, on every path - including
// early returns and exceptions.

#include <cstdio>
#include <cstdlib>
#include <memory>
#include <new>
#include <string>
#include <utility>

namespace Lapis {

// Deleter that calls a C function: UniquePtr<FILE, &std::fclose>.
template <auto Fn>
struct FnDeleter {
    template <typename T>
    void operator()(T* p) const noexcept { if (p) Fn(p); }
};
template <typename T, auto Fn>
using UniquePtr = std::unique_ptr<T, FnDeleter<Fn>>;

struct FreeDeleter {
    void operator()(void* p) const noexcept { std::free(p); }
};
// Memory from malloc() (e.g. luau_compile's bytecode).
template <typename T>
using MallocPtr = std::unique_ptr<T, FreeDeleter>;

using UniqueFile = UniquePtr<std::FILE, &std::fclose>;

inline UniqueFile OpenFile(const std::string& path, const char* mode) { return UniqueFile(std::fopen(path.c_str(), mode)); }

// Runs a callable when the scope ends (unless dismissed).
template <typename F>
class ScopeGuard {
public:
    explicit ScopeGuard(F f) noexcept : m_F(std::move(f)) {}
    ~ScopeGuard() { if (m_Active) m_F(); }
    ScopeGuard(const ScopeGuard&) = delete;
    ScopeGuard& operator=(const ScopeGuard&) = delete;
    void Dismiss() noexcept { m_Active = false; }

private:
    F m_F;
    bool m_Active = true;
};
template <typename F>
ScopeGuard<F> OnScopeExit(F f) { return ScopeGuard<F>(std::move(f)); }

// A dynamically loaded library (LoadLibrary / dlopen), closed on destruction.
class SharedLibrary {
public:
    SharedLibrary() = default;
    explicit SharedLibrary(const std::string& path, bool global = false) { Open(path, global); }
    ~SharedLibrary() { Close(); }
    SharedLibrary(SharedLibrary&& o) noexcept : m_Handle(std::exchange(o.m_Handle, nullptr)) {}
    SharedLibrary& operator=(SharedLibrary&& o) noexcept {
        if (this != &o) { Close(); m_Handle = std::exchange(o.m_Handle, nullptr); }
        return *this;
    }
    SharedLibrary(const SharedLibrary&) = delete;
    SharedLibrary& operator=(const SharedLibrary&) = delete;

    bool Open(const std::string& path, bool global = false);   // closes the previous one
    void Close() noexcept;
    void* Symbol(const char* name) const;
    template <typename Fn>
    Fn Get(const char* name) const { return reinterpret_cast<Fn>(Symbol(name)); }

    bool IsOpen() const { return m_Handle != nullptr; }
    explicit operator bool() const { return m_Handle != nullptr; }
    void* Native() const { return m_Handle; }

private:
    void* m_Handle = nullptr;
};

// Holds a T that is constructed in place and deliberately never destroyed
// (like Abseil's / Chromium's NoDestructor). For process-lifetime objects that
// must survive static destruction - above all shared libraries that cannot be
// unloaded safely: graphics drivers and language runtimes keep worker threads
// and atexit handlers that may still run after static destructors, so they
// stay loaded until the OS tears the process down. No heap allocation.
//   static NoDestructor<SharedLibrary> s_EGL;   s_EGL->Open("libEGL.so.1");
template <typename T>
class NoDestructor {
public:
    template <typename... Args>
    explicit NoDestructor(Args&&... args) { ::new (static_cast<void*>(m_Storage)) T(std::forward<Args>(args)...); }
    NoDestructor(const NoDestructor&) = delete;
    NoDestructor& operator=(const NoDestructor&) = delete;
    // No destructor on purpose: ~T() never runs.

    T& operator*() noexcept { return *Get(); }
    T* operator->() noexcept { return Get(); }
    T* Get() noexcept { return std::launder(reinterpret_cast<T*>(m_Storage)); }

private:
    alignas(T) unsigned char m_Storage[sizeof(T)];
};

} // namespace Lapis
