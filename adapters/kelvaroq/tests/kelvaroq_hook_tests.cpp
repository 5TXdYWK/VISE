// Verifies the Kelvaroq script-hook contract: export name, invalid-info
// rejection, one-shot callback, and passing the hook folder to VISE Core.
#include <windows.h>

#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>

namespace {

struct KelvaroqTitleInfo {
    unsigned int struct_size;
    unsigned int version;
    void* image_base;
    unsigned long long image_size;
    const wchar_t* exe_path;
};

using TitleMappedFn = int(__cdecl*)(const KelvaroqTitleInfo*);

int fail(const char* message)
{
    std::fprintf(stderr, "FAIL: %s (error=%lu)\n", message, GetLastError());
    return 1;
}

bool copy_dll(const std::filesystem::path& from, const std::filesystem::path& to)
{
    std::error_code ec;
    std::filesystem::copy_file(from, to, std::filesystem::copy_options::overwrite_existing, ec);
    return !ec;
}

} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc != 3) {
        std::fprintf(stderr, "usage: kelvaroq_hook_tests <hook.dll> <fake_core.dll>\n");
        return 2;
    }

    const std::filesystem::path source_hook = std::filesystem::absolute(argv[1]);
    const std::filesystem::path source_core = std::filesystem::absolute(argv[2]);
    const std::filesystem::path temp = std::filesystem::temp_directory_path() /
        (L"vise-kelvaroq-test-" + std::to_wstring(GetCurrentProcessId()));
    std::error_code ec;
    std::filesystem::remove_all(temp, ec);
    std::filesystem::create_directories(temp, ec);
    if (ec)
        return fail("create temp directory");

    const std::filesystem::path hook = temp / L"vise_kelvaroq_hook.dll";
    const std::filesystem::path core = temp / L"vise_core.dll";
    if (!copy_dll(source_hook, hook) || !copy_dll(source_core, core))
        return fail("copy test DLLs");

    HMODULE module = LoadLibraryW(hook.c_str());
    if (module == nullptr)
        return fail("LoadLibraryW(hook)");
    const auto callback = reinterpret_cast<TitleMappedFn>(
        reinterpret_cast<void*>(GetProcAddress(module, "kelvaroq_on_title_mapped")));
    if (callback == nullptr)
        return fail("missing kelvaroq_on_title_mapped export");

    KelvaroqTitleInfo info{};
    info.struct_size = 32;
    info.version = 1;
    info.image_base = reinterpret_cast<void*>(static_cast<std::uintptr_t>(0x140000000ull));
    info.image_size = 0x1000;
    info.exe_path = L"C:\\game\\game_scarlett_master.exe";

    if (callback(nullptr) == 0)
        return fail("null info must be refused");

    // The guard above makes the callback one-shot; exercise the real path in a
    // second copy of the hook so the invalid call does not mask it.
    const std::filesystem::path temp2 = temp / L"copy2";
    std::filesystem::create_directories(temp2, ec);
    const std::filesystem::path hook2 = temp2 / L"vise_kelvaroq_hook.dll";
    const std::filesystem::path core2 = temp2 / L"vise_core.dll";
    if (!copy_dll(source_hook, hook2) || !copy_dll(source_core, core2))
        return fail("copy second test DLL set");

    HMODULE module2 = LoadLibraryW(hook2.c_str());
    if (module2 == nullptr)
        return fail("LoadLibraryW(hook2)");
    const auto callback2 = reinterpret_cast<TitleMappedFn>(
        reinterpret_cast<void*>(GetProcAddress(module2, "kelvaroq_on_title_mapped")));
    if (callback2 == nullptr)
        return fail("missing export in second copy");

    const int result = callback2(&info);
    if (result != 0)
        return fail("valid title info must be accepted");

    const std::filesystem::path mark = temp2 / L"fake_bootstrap_called.txt";
    std::ifstream in(mark, std::ios::binary);
    if (!in)
        return fail("fake core bootstrap was not called");
    std::wstring root;
    wchar_t buffer[1024]{};
    in.read(reinterpret_cast<char*>(buffer), sizeof(buffer) - sizeof(wchar_t));
    root.assign(buffer, static_cast<std::size_t>(in.gcount()) / sizeof(wchar_t));
    std::wstring expected = temp2.wstring();
    if (!root.empty() && (root.back() == L'\\' || root.back() == L'/'))
        root.pop_back();
    while (!expected.empty() && (expected.back() == L'\\' || expected.back() == L'/'))
        expected.pop_back();
    if (_wcsicmp(root.c_str(), expected.c_str()) != 0) {
        std::fwprintf(stderr, L"FAIL: bootstrap root mismatch: got '%ls' expected '%ls'\n",
                      root.c_str(), expected.c_str());
        return 1;
    }

    // Callback must be one-shot: a second call is a harmless no-op.
    if (callback2(&info) != 0)
        return fail("second callback must be a no-op");

    std::filesystem::remove_all(temp, ec);
    std::printf("kelvaroq hook adapter: ok\n");
    return 0;
}
