#include "legacy_region_hook.h"

#include <cstring>
#include <dlfcn.h>

namespace {

    struct SymbolTarget {
        const char *symbol;
        bool stringResult;
    };

    // Symbols exported by HyperOS 3's libmicontinuity.so. The enum getters return RegionType (1 = cn, 2 = global)
    // The string getters return std::string via the ARM64 indirect return pointer in x8
    const SymbolTarget kTargets[] = {
            {"_ZN4lyra8identity13device_module16DeviceModuleImpl15GetDeviceRegionEv",       false},
            {"_ZN4lyra8identity13device_module12MiDeviceBase15GetDeviceRegionEv",           false},
            {"_ZN4lyra8identity13device_module14DeviceInfoImpl15GetDeviceRegionEv",         false},
            {"_ZN4lyra8identity13device_module14DeviceInfoImpl21GetGlobalDeviceRegionEv",   false},
            {"_ZN4lyra8identity13device_module12MiDeviceBase14GetBuildRegionEv",            true},
            {"_ZN4lyra8identity13device_module16DeviceModuleImpl14GetBuildRegionEv",        true},
            {"_ZNK4lyra10continuity10networking22TrustedDeviceInfoInner14GetBuildRegionEv", true},
    };

    void *resolve(const char *symbol) {
        return dlsym(RTLD_DEFAULT, symbol);
    }

}  // namespace

bool LegacyRegionHook::available() {
    if (installed_) return true;
    return resolve(kTargets[0].symbol) != nullptr;
}

bool LegacyRegionHook::install() {
    if (installed_) return true;
    if (!available()) return false;

    size_t okCount = 0;
    for (const auto &target: kTargets) {
        void *fn = resolve(target.symbol);
        if (fn == nullptr) {
            logWarn("native hook: legacy symbol missing: %s", target.symbol);
            continue;
        }
        if (hookOnce(fn, target.stringResult
                         ? reinterpret_cast<void *>(fakeBuildRegion)
                         : reinterpret_cast<void *>(fakeRegionEnum),
                     target.symbol)) {
            ++okCount;
        }
    }
    installed_ = okCount > 0;
    return installed_;
}
