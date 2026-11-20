#include "vtable_region_hook.h"

#include <cstring>

namespace {

    // libmicontinuity.so (HyperOS 4, 18.02.01 / MI Connect 6.0.434.10).
    // Each entry is the ADDRESS OF A VTABLE POINTER SLOT, not the vtable base:
    //   fn = *(void **)(lib_base + slotRva)
    // The slot indices were calibrated against HyperOS 3, where the same getters
    // were exported and their addresses could be matched to vtable entries.
    struct VtableTarget {
        uintptr_t slotRva;
        bool stringResult;
        const char *label;
    };

    const VtableTarget kTargets[] = {
            // DeviceModuleImpl vtable (pointer slot 21)
            {0x7d8d88, true, "DeviceModuleImpl::GetBuildRegion"},
            // DeviceInfoImpl vtable (pointer slot 10)
            {0x7d8ec8, true, "DeviceInfoImpl::GetBuildRegion"},
            // MiDeviceBase vtable (pointer slot 10; shared with DeviceInfoImpl
            // and de-duplicated by hookOnce()).
            {0x7d8f70, true, "MiDeviceBase::GetBuildRegion"},
    };

    // The RegionType enum getters (pointer slots 0x7d8d80 / 0x7d8ec0 / 0x7d8f68) are deliberately NOT hooked
    // Replacing those enum values causes mi_connect_service ANRs and cloud device-update failures:
    // NetWorker::UpdateDevice error_code -1

    // Not ported: TrustedDeviceInfoInner::GetBuildRegion. In HyperOS 3 it was an exported, non-virtual one-line accessor
    // In HyperOS 4 it is internalized and has no vtable slot, so there is no stable way to resolve it at runtime
    // The region it stores still comes from the Java-side getters, which remain hooked

    bool libraryLooksLikeOs4(uintptr_t base, uintptr_t end, uintptr_t textStart, uintptr_t textEnd) {
        if (base == 0 || textStart == 0 || textEnd <= textStart || end <= base) {
            return false;
        }
        auto fn = reinterpret_cast<uintptr_t>(*reinterpret_cast<void **>(base + kTargets[0].slotRva));
        return fn >= textStart && fn < textEnd;
    }

}  // namespace

bool VtableRegionHook::available() {
    uintptr_t base = 0, end = 0, textStart = 0, textEnd = 0;
    if (!findLibraryBase("libmicontinuity.so", &base, &end, &textStart, &textEnd)) {
        return false;
    }
    return libraryLooksLikeOs4(base, end, textStart, textEnd);
}

void VtableRegionHook::install() {
    uintptr_t base = 0, end = 0, textStart = 0, textEnd = 0;
    if (!findLibraryBase("libmicontinuity.so", &base, &end, &textStart, &textEnd)) {
        return;
    }
    if (!libraryLooksLikeOs4(base, end, textStart, textEnd)) return;

    for (const auto &target: kTargets) {
        auto fn = *reinterpret_cast<void **>(base + target.slotRva);
        auto address = reinterpret_cast<uintptr_t>(fn);
        if (fn == nullptr || address < textStart || address >= textEnd) {
            logWarn("native hook: invalid vtable entry for %s", target.label);
            continue;
        }
        hookOnce(fn,
                 target.stringResult
                 ? reinterpret_cast<void *>(fakeBuildRegion)
                 : reinterpret_cast<void *>(fakeRegionEnum),
                 target.label);
    }
}

void VtableRegionHook::onLibraryLoaded(const char *name, void *handle) {
    (void) handle;
    if (name != nullptr && strstr(name, "libmicontinuity.so") != nullptr) {
        install();
    }
}
