#pragma once

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <limits>
#include <type_traits>

namespace psm {

bool OpenStockCodeWitness() noexcept;
void CloseStockCodeWitness() noexcept;
bool StockCodeMatches(std::uintptr_t site) noexcept;
bool StockDataMatches(std::uintptr_t address, const void* bytes, std::size_t size) noexcept;

inline bool StockCodeSpanMatches(std::uintptr_t site, std::size_t size) noexcept {
    constexpr std::size_t witness_size = 16;
    if (!size || size - 1 > (std::numeric_limits<std::uintptr_t>::max)() - site) return false;
    for (std::size_t offset = 0; offset + witness_size < size; offset += witness_size) {
        if (!StockCodeMatches(site + offset)) return false;
    }
    return StockCodeMatches(site + (size > witness_size ? size - witness_size : 0));
}

inline bool ValidNativeStatStride(std::uintptr_t stride) noexcept {
    // The native stat readers reach at least the qword at +0x38.
    return stride >= 0x40 && stride <= 0x400 && stride % alignof(std::int64_t) == 0;
}

template <typename T>
bool ReadField(std::uintptr_t base, std::uintptr_t offset, T& value) noexcept {
    static_assert(std::is_trivially_copyable_v<T>);
    if (base < 0x10000 || offset > (std::numeric_limits<std::uintptr_t>::max)() - base) {
        return false;
    }
    __try {
        std::memcpy(&value, reinterpret_cast<const void*>(base + offset), sizeof value);
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

inline bool ExecutableImageAddress(HMODULE module, std::uintptr_t address) noexcept {
    MEMORY_BASIC_INFORMATION region{};
    if (!module ||
        !VirtualQuery(reinterpret_cast<const void*>(address), &region, sizeof region) ||
        region.AllocationBase != module || region.Type != MEM_IMAGE || region.State != MEM_COMMIT ||
        (region.Protect & PAGE_GUARD)) {
        return false;
    }
    const auto access = region.Protect & 0xff;
    return access == PAGE_EXECUTE || access == PAGE_EXECUTE_READ ||
           access == PAGE_EXECUTE_READWRITE || access == PAGE_EXECUTE_WRITECOPY;
}

inline bool InsideNativeFunction(HMODULE module, std::uintptr_t entry, std::uintptr_t site) noexcept {
    if (!ExecutableImageAddress(module, entry) || !ExecutableImageAddress(module, site) || entry > site) {
        return false;
    }
    DWORD64 image = 0;
    const auto* extent = RtlLookupFunctionEntry(site, &image, nullptr);
    if (!extent || image != reinterpret_cast<std::uintptr_t>(module) ||
        site < image + extent->BeginAddress || site >= image + extent->EndAddress) {
        return false;
    }

    // MSVC can give a cold or optimized block its own chained unwind entry.
    auto current = *extent;
    constexpr unsigned kChainedInfo = 4;
    for (int i = 0; i < 8; ++i) {
        if (image + current.BeginAddress == entry) {
            return true;
        }

        struct UnwindHeader {
            std::uint8_t version_flags;
            std::uint8_t prolog_size;
            std::uint8_t code_count;
            std::uint8_t frame;
        } unwind{};
        if (!ReadField(image, current.UnwindData, unwind) ||
            ((unwind.version_flags >> 3) & kChainedInfo) == 0) {
            return false;
        }
        const unsigned padded_codes = (unwind.code_count + 1u) & ~1u;
        const auto chained_record = current.UnwindData + sizeof(UnwindHeader) + padded_codes * 2u;
        if (!ReadField(image, chained_record, current)) {
            return false;
        }
    }
    return false;
}

}  // namespace psm
