#pragma once

#include "region_hook.h"

// HyperOS 4 strategy: Xiaomi internalized its symbols (only JNI exports remain in .dynsym).
// The vtable of each region provider still contains the address of every hidden getter.
// Resolving the vtable slot at runtime gives the real function address for the inline hook.
class VtableRegionHook : public RegionHook {
public:
    VtableRegionHook() : RegionHook("os4-vtable") {}

    bool available() override;

    void install() override;

    void onLibraryLoaded(const char *name, void *handle) override;
};
