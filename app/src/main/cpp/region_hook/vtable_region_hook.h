#pragma once

#include "region_hook.h"

#include <mutex>
#include <vector>

// HyperOS 4 strategy: Xiaomi internalized its C++ symbols (only JNI exports remain in .dynsym),
// but RTTI and __PRETTY_FUNCTION__ log strings remain intact. We locate the primary vtables of
// DeviceModuleImpl, DeviceInfoImpl, and MiDeviceBase dynamically via RTTI, identify each
// GetBuildRegion() slot without hardcoded RVAs or slot indices, and patch the vtable entries.
class VtableRegionHook : public RegionHook {
public:
    VtableRegionHook() : RegionHook("os4-vtable") {}

    bool available() override;

    bool install() override;

    bool isInstalled() const override { return installed_; }

private:
    struct ResolvedTarget {
        void **slotPtr = nullptr;
        void *origFn = nullptr;
        bool safeToInlineHook = false;
        const char *label = nullptr;
    };

    bool ensureResolvedLocked();

    mutable std::mutex mutex_;
    uintptr_t resolvedBase_ = 0;
    bool resolvedOk_ = false;
    bool installed_ = false;
    std::vector<ResolvedTarget> targets_;
};
