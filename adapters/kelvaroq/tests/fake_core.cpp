// Minimal stand-in for vise_core.dll used by the Kelvaroq hook test.
#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#  define NOMINMAX
#endif

#include <windows.h>

#include <string>

extern "C" __declspec(dllexport) int __cdecl vise_core_bootstrap(const wchar_t* root_dir)
{
    if (root_dir == nullptr || root_dir[0] == L'\0')
        return 0;
    std::wstring path = root_dir;
    if (path.back() != L'\\' && path.back() != L'/')
        path.push_back(L'\\');
    path.append(L"fake_bootstrap_called.txt");
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE)
        return 0;
    const std::wstring text = root_dir;
    DWORD written = 0;
    WriteFile(file, text.data(), static_cast<DWORD>(text.size() * sizeof(wchar_t)), &written, nullptr);
    CloseHandle(file);
    return 1;
}

extern "C" __declspec(dllexport) void __cdecl vise_core_shutdown(void)
{
}
