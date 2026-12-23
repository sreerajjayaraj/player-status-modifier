#include "native_access.h"

#include <cdal/hooks.hpp>

#include <array>
#include <cstddef>

namespace psm {
namespace {
const void* g_stock = nullptr;
constexpr std::size_t kWitnessBytes = 16;
}

bool OpenStockCodeWitness() noexcept {
    wchar_t module_path[32768];
    const auto size = GetModuleFileNameW(nullptr, module_path, ARRAYSIZE(module_path));
    if (!size || size >= ARRAYSIZE(module_path)) {
        return false;
    }
    const auto file = CreateFileW(module_path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE,
                                  nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) {
        return false;
    }
    const auto mapping = CreateFileMappingW(file, nullptr, PAGE_READONLY | SEC_IMAGE_NO_EXECUTE, 0, 0, nullptr);
    CloseHandle(file);
    if (!mapping) {
        return false;
    }
    g_stock = MapViewOfFile(mapping, FILE_MAP_READ, 0, 0, 0);
    CloseHandle(mapping);
    return g_stock != nullptr;
}

void CloseStockCodeWitness() noexcept {
    if (g_stock) {
        UnmapViewOfFile(g_stock);
        g_stock = nullptr;
    }
}

bool StockDataMatches(std::uintptr_t address, const void* bytes, std::size_t size) noexcept {
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!g_stock || !base || address < base || !bytes || !size) return false;
    __try {
        return std::memcmp(static_cast<const std::byte*>(g_stock) + (address - base), bytes, size) == 0;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

bool StockCodeMatches(std::uintptr_t site) noexcept {
    const auto image = GetModuleHandleW(nullptr);
    const auto base = reinterpret_cast<std::uintptr_t>(image);
    if (!g_stock || !ExecutableImageAddress(image, site) ||
        !ExecutableImageAddress(image, site + kWitnessBytes - 1)) {
        return false;
    }

    std::array<std::byte, kWitnessBytes> disk{};
    std::array<std::byte, kWitnessBytes> live{};
    return ReadField(reinterpret_cast<std::uintptr_t>(g_stock), site - base, disk) &&
           cdal_read_original(site, live.data(), live.size(), nullptr) == CDAL_OK &&
           disk == live;
}
}  // namespace psm
