#pragma once
// Force-included only by the offline mapped-startup-test target. The production
// DLL always uses the Windows API and its actual process guard.
#include <Windows.h>
inline HMODULE fixtureImage = nullptr;
inline bool fixtureCombatPresent = false;
inline HMODULE FixtureModule(LPCWSTR name) {
    // Simulate the presence query only. Never run the optional ASI.
    if (name && !_wcsicmp(name, L"CombatEvolved.asi"))
        return fixtureCombatPresent ? GetModuleHandleW(nullptr) : nullptr;
    return name ? GetModuleHandleW(name) : fixtureImage;
}
inline DWORD FixtureName(HMODULE module, LPWSTR path, DWORD size) {
    return GetModuleFileNameW(module ? module : fixtureImage, path, size);
}
#define GetModuleFileNameW FixtureName
#define GetModuleHandleW FixtureModule
