#pragma once
#include "cmm_ini_edit.hpp"
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>
#include <atomic>
#include <cstdint>
#include <limits>

namespace cmm_ini::detail {
struct Snapshot {
    std::string bytes;
    bool exists = false;
    bool operator==(const Snapshot&) const = default;
};

inline bool ReadSnapshot(const std::wstring& path, Snapshot& out) {
    out = {};
    const HANDLE file = CreateFileW(path.c_str(), GENERIC_READ,
        FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        const auto error = GetLastError();
        return error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND;
    }
    struct FileHandle { HANDLE file; ~FileHandle() { CloseHandle(file); } } owner{file};
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file, &size) || size.QuadPart < 0 ||
        size.QuadPart > (std::numeric_limits<int>::max)()) return false;
    out.bytes.resize(static_cast<std::size_t>(size.QuadPart));
    DWORD received = 0;
    out.exists = true;
    const auto length = static_cast<DWORD>(out.bytes.size());
    return !length || (ReadFile(file, out.bytes.data(), length, &received, nullptr) && received == length);
}

inline bool PatchEncodedIni(std::string_view input, std::span<const Edit> changes, std::string& output) {
    if (input.starts_with("\xFE\xFF") || input.starts_with(std::string_view("\xFF\xFE\0\0", 4))) return false;
    if (!input.starts_with("\xFF\xFE")) return PatchIni(input, changes, output);
    static_assert(sizeof(wchar_t) == 2);
    const auto length = input.size() - 2;
    if (length % 2 || length > (std::numeric_limits<int>::max)()) return false;
    std::wstring wide(length / 2, L'\0');
    std::memcpy(wide.data(), input.data() + 2, length);
    std::string utf8, modified;
    if (!wide.empty()) {
        const auto count = static_cast<int>(wide.size());
        const auto bytes = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), count, nullptr, 0, nullptr, nullptr);
        if (!bytes) return false;
        utf8.resize(static_cast<std::size_t>(bytes));
        if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, wide.data(), count, utf8.data(), bytes, nullptr, nullptr) != bytes) return false;
    }
    if (!PatchIni(utf8, changes, modified) || modified.size() > (std::numeric_limits<int>::max)()) return false;
    const auto bytes = static_cast<int>(modified.size());
    const auto units = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, modified.data(), bytes, nullptr, 0);
    if (!units && bytes) return false;
    wide.resize(static_cast<std::size_t>(units));
    if (units && MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, modified.data(), bytes, wide.data(), units) != units) return false;
    output.assign("\xFF\xFE", 2);
    output.append(reinterpret_cast<const char*>(wide.data()), wide.size() * sizeof(wchar_t));
    return true;
}

enum class SaveResult { Saved, Failed, Changed };

inline SaveResult SaveIni(const std::wstring& path, std::span<const Edit> changes) {
    Snapshot existing;
    std::string updated;
    if (!ReadSnapshot(path, existing) || !existing.exists || !PatchEncodedIni(existing.bytes, changes, updated) ||
        updated.size() > (std::numeric_limits<DWORD>::max)()) return SaveResult::Failed;
    if (existing.bytes == updated) return SaveResult::Saved;
    static std::atomic<unsigned> serial{0};
    const auto temporary = path + L".cmm-" + std::to_wstring(GetCurrentProcessId()) + L"-" +
                           std::to_wstring(serial.fetch_add(1, std::memory_order_relaxed)) + L".tmp";
    const HANDLE file = CreateFileW(temporary.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return SaveResult::Failed;
    struct Temporary {
        const wchar_t* path;
        ~Temporary() { if (path) DeleteFileW(path); }
    } temp{temporary.c_str()};
    DWORD written = 0;
    const auto count = static_cast<DWORD>(updated.size());
    const bool wrote = WriteFile(file, updated.data(), count, &written, nullptr) && written == count && FlushFileBuffers(file);
    CloseHandle(file);
    if (!wrote) return SaveResult::Failed;
    Snapshot current;
    if (!ReadSnapshot(path, current)) return SaveResult::Failed;
    if (existing != current) return SaveResult::Changed;
    if (!ReplaceFileW(path.c_str(), temporary.c_str(), nullptr, 0, nullptr, nullptr)) return SaveResult::Failed;
    temp.path = nullptr;
    WritePrivateProfileStringW(nullptr, nullptr, nullptr, path.c_str());
    return SaveResult::Saved;
}
} // namespace cmm_ini::detail
