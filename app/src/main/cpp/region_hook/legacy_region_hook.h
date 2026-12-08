#pragma once

#include "region_hook.h"

// HyperOS 3: the lyra region getters are exported C++ symbols, so a plain dlsym() finds all hook targets.
class LegacyRegionHook : public RegionHook {
public:
    LegacyRegionHook() : RegionHook("legacy-symbols") {}

    bool available() override;

    bool install() override;

    [[nodiscard]] bool isInstalled() const override { return installed_; }

private:
    bool installed_ = false;
};
