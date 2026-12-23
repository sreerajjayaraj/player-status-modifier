#include "config.h"
#include "features.h"
#include "logger.h"
#include "menu_item_policy_v1.h"
#include "native_access.h"

#include <immintrin.h>

#include <atomic>
#include <cstdint>

namespace psm {
namespace {
using Request = menu_item_policy_v1::Request;
using Policy = std::uint32_t(__fastcall*)(const Request*, std::int64_t*, void*);
using PolicyVersion = std::uint32_t(__fastcall*)();
using RegisterPolicy = std::uint32_t(__fastcall*)(Policy, void*, std::uint64_t*);

HMODULE g_provider = nullptr;
std::atomic<bool> g_registered{false};
std::atomic<unsigned> g_samples{0};
bool g_provider_rejected = false;

bool WriteQuantity(std::int64_t* output, std::int64_t quantity) noexcept {
    if (!output) {
        return false;
    }
    __try {
        *output = quantity;
        return true;
    } __except (EXCEPTION_EXECUTE_HANDLER) {
        return false;
    }
}

std::uint32_t __fastcall ScaleQuantity(const Request* input, std::int64_t* output, void*) {
    const auto previous_error = GetLastError();
    const auto previous_fp_control = _mm_getcsr();
    std::uint32_t handled = 0;
    try {
        if (g_registered.load(std::memory_order_acquire)) {
            const auto config = GetConfig();
            Request request{};
            std::int64_t quantity = 0;
            if (config.general.enabled &&
                ReadField(reinterpret_cast<std::uintptr_t>(input), 0, request) &&
                menu_item_policy_v1::Quantity(request, config.items.gain_multiplier, quantity) &&
                WriteQuantity(output, quantity)) {
                handled = 1;
                if (g_samples.fetch_add(1, std::memory_order_relaxed) < 32) {
                    Log("items: DesertLink Add Item V1 requested=%lld authored=%lld",
                        static_cast<long long>(request.quantity), static_cast<long long>(quantity));
                }
            }
        }
    } catch (...) {
        // The provider receives either one valid scaled quantity or pass-through.
    }
    _mm_setcsr(previous_fp_control);
    SetLastError(previous_error);
    return handled;
}

bool HasLocalExport(HMODULE provider, FARPROC function) noexcept {
    return function && ExecutableImageAddress(provider, reinterpret_cast<std::uintptr_t>(function));
}
}  // namespace

bool MenuItemPolicyAvailable() noexcept {
    return g_registered.load(std::memory_order_acquire);
}

void PollMenuPolicy(cdal::Feature& feature) {
    if (g_provider || g_provider_rejected) {
        return;
    }

    HMODULE provider = nullptr;
    if (!GetModuleHandleExW(0, L"DesertLinkModMenu.asi", &provider)) {
        return;
    }
    const auto version = GetProcAddress(provider, "DesertLinkAddItemPolicyVersion");
    const auto install = GetProcAddress(provider, "DesertLinkAddItemPolicyRegisterV1");
    const auto remove = GetProcAddress(provider, "DesertLinkAddItemPolicyUnregisterV1");
    if (!HasLocalExport(provider, version) || !HasLocalExport(provider, install) ||
        !HasLocalExport(provider, remove) || reinterpret_cast<PolicyVersion>(version)() != 1) {
        FreeLibrary(provider);
        g_provider_rejected = true;
        Disable(feature, "DesertLink did not expose its supported Add Item policy V1 ABI");
        return;
    }

    std::uint64_t token = 0;
    const auto status = reinterpret_cast<RegisterPolicy>(install)(ScaleQuantity, nullptr, &token);
    if (status != 0 || !token) {
        FreeLibrary(provider);
        g_provider_rejected = true;
        Disable(feature, "DesertLink declined Add Item policy registration");
        return;
    }
    g_provider = provider;
    g_registered.store(true, std::memory_order_release);
    feature.on();
    Log("items: DesertLink Add Item policy V1 registered; provider uses one quantity for both native plans");
}
}  // namespace psm
