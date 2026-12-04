#pragma once

#include <cstdio>
#include <filesystem>

#ifdef _WIN32
#  define WIN32_LEAN_AND_MEAN
#  define NOMINMAX
#  include <windows.h>
#else
#  include <dlfcn.h>
#endif

class FixtureModule {
public:
    explicit FixtureModule(const std::filesystem::path& file) noexcept
    {
#ifdef _WIN32
        module_ = LoadLibraryExW(file.c_str(), nullptr,
                                LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR |
                                LOAD_LIBRARY_SEARCH_SYSTEM32);
        if (!module_)
            std::fprintf(stderr, "LoadLibraryExW failed: %lu\n",
                         static_cast<unsigned long>(GetLastError()));
#else
        module_ = dlopen(file.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!module_)
            std::fprintf(stderr, "dlopen failed: %s\n", dlerror());
#endif
    }
    ~FixtureModule()
    {
        if (!module_)
            return;
#ifdef _WIN32
        FreeLibrary(module_);
#else
        dlclose(module_);
#endif
    }
    FixtureModule(const FixtureModule&) = delete;
    FixtureModule& operator=(const FixtureModule&) = delete;

    template <typename Function>
    Function symbol(const char* name) const noexcept
    {
        if (!module_)
            return nullptr;
#ifdef _WIN32
        return reinterpret_cast<Function>(
            GetProcAddress(module_, name));
#else
        return reinterpret_cast<Function>(
            dlsym(module_, name));
#endif
    }
private:
#ifdef _WIN32
    HMODULE module_ = nullptr;
#else
    void* module_ = nullptr;
#endif
};
