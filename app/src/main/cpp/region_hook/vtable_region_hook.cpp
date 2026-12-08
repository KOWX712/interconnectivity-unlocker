#include "vtable_region_hook.h"

#include <algorithm>
#include <cstring>

namespace {

    constexpr const char *kTargetLib = "libmicontinuity.so";

    // Itanium C++ ABI RTTI type_info names (present in .rodata even when .dynsym is stripped).
    constexpr const char *kRttiDeviceModuleImpl = "N4lyra8identity13device_module16DeviceModuleImplE";
    constexpr const char *kRttiDeviceInfoImpl = "N4lyra8identity13device_module14DeviceInfoImplE";
    constexpr const char *kRttiMiDeviceBase = "N4lyra8identity13device_module12MiDeviceBaseE";

    // __PRETTY_FUNCTION__ and property anchors used to identify GetDeviceRegion() dynamically.
    constexpr const char *kAnchorDevModGetRegion =
            "virtual RegionType lyra::identity::device_module::DeviceModuleImpl::GetDeviceRegion()";
    constexpr const char *kAnchorDevInfoGetGlobalRegion =
            "RegionType lyra::identity::device_module::DeviceInfoImpl::GetGlobalDeviceRegion()";
    constexpr const char *kAnchorRoMiuiRegion = "ro.miui.region";

    // The RegionType enum getters (GetDeviceRegion) are deliberately NOT hooked:
    // replacing those enum values causes mi_connect_service ANRs and cloud device-update failures:
    //   NetWorker::UpdateDevice error_code -1
    //
    // Not ported: TrustedDeviceInfoInner::GetBuildRegion. In HyperOS 4 it is internalized and
    // non-virtual; its value for the local device comes from DeviceModuleImpl::GetBuildRegion(),
    // and Java queries go through DevRepoNative.getStringProperty (hooked by DevRepoHook).

    struct VtableInfo {
        uintptr_t base = 0;  // address of vtable[0]
        std::vector<uintptr_t> slots;
    };

    std::vector<uintptr_t> findExactCString(const LibraryImage &lib, const char *needle) {
        std::vector<uintptr_t> hits;
        size_t len = strlen(needle);
        if (len == 0) return hits;

        for (const auto &seg: lib.roSegments) {
            if (seg.end <= seg.start || seg.end - seg.start < len + 1) continue;
            const auto *start = reinterpret_cast<const unsigned char *>(seg.start);
            auto segSize = static_cast<size_t>(seg.end - seg.start);
            size_t pos = 0;
            while (pos + len < segSize) {
                const void *found = memchr(start + pos, needle[0], segSize - pos - len);
                if (found == nullptr) break;
                auto off = static_cast<size_t>(static_cast<const unsigned char *>(found) - start);
                if (memcmp(start + off, needle, len + 1) == 0 &&
                    (off == 0 || start[off - 1] == '\0')) {
                    hits.push_back(seg.start + off);
                }
                pos = off + 1;
            }
        }
        return hits;
    }

    std::vector<SegmentRange> relroScanRanges(const LibraryImage &lib) {
        if (lib.relroEnd > lib.relroStart) {
            return {{lib.relroStart, lib.relroEnd}};
        }
        return lib.rwSegments;
    }

    bool findPrimaryVtable(const LibraryImage &lib, const char *rttiName, VtableInfo *out) {
        auto nameAddrs = findExactCString(lib, rttiName);
        if (nameAddrs.empty()) return false;

        auto ranges = relroScanRanges(lib);
        constexpr uintptr_t kPtrSize = sizeof(uintptr_t);

        for (uintptr_t nameAddr: nameAddrs) {
            for (const auto &tiRange: ranges) {
                uintptr_t pStart = (tiRange.start + kPtrSize - 1) & ~(kPtrSize - 1);
                for (uintptr_t p = pStart; p + kPtrSize <= tiRange.end; p += kPtrSize) {
                    if (*reinterpret_cast<const uintptr_t *>(p) != nameAddr) continue;
                    // Itanium std::type_info layout: { void *vtable; const char *__type_name; ... }
                    if (p < tiRange.start + kPtrSize) continue;
                    uintptr_t typeinfo = p - kPtrSize;
                    if (*reinterpret_cast<const uintptr_t *>(typeinfo) == 0) continue;

                    for (const auto &vtRange: ranges) {
                        uintptr_t qStart = (vtRange.start + kPtrSize - 1) & ~(kPtrSize - 1);
                        for (uintptr_t q = qStart; q + 2 * kPtrSize <= vtRange.end; q += kPtrSize) {
                            if (*reinterpret_cast<const uintptr_t *>(q) != typeinfo) continue;
                            // Primary vtable has offset_to_top == 0 immediately before the RTTI slot.
                            if (q < vtRange.start + kPtrSize) continue;
                            if (*reinterpret_cast<const intptr_t *>(q - kPtrSize) != 0) continue;

                            uintptr_t vt0 = q + kPtrSize;
                            uintptr_t fn0 = *reinterpret_cast<const uintptr_t *>(vt0);
                            if (!lib.isInExec(fn0)) continue;

                            VtableInfo info{};
                            info.base = vt0;
                            constexpr size_t kMaxSlots = 64;
                            for (size_t k = 0; k < kMaxSlots && vt0 + (k + 1) * kPtrSize <= vtRange.end; ++k) {
                                uintptr_t fn = *reinterpret_cast<const uintptr_t *>(vt0 + k * kPtrSize);
                                if (!lib.isInExec(fn)) break;
                                info.slots.push_back(fn);
                            }
                            if (!info.slots.empty()) {
                                *out = std::move(info);
                                return true;
                            }
                        }
                    }
                }
            }
        }
        return false;
    }

    uintptr_t nextHigherFunction(const std::vector<uintptr_t> &sortedFns, uintptr_t fn, uintptr_t fallbackEnd) {
        auto it = std::upper_bound(sortedFns.begin(), sortedFns.end(), fn);
        if (it != sortedFns.end()) return *it;
        return fallbackEnd;
    }

    bool functionRefsAddress(const LibraryImage &lib, uintptr_t fn, uintptr_t upperBound, uintptr_t target) {
        if (!lib.isInExec(fn)) return false;
        uintptr_t segEnd = lib.execEndFor(fn);
        uintptr_t maxScan = fn + 256u * 4u;
        uintptr_t limit = std::min({segEnd, upperBound, maxScan});

        uintptr_t adrpPage[32]{};
        bool hasPage[32]{};

        for (uintptr_t pc = fn; pc + 4 <= limit; pc += 4) {
            uint32_t insn = *reinterpret_cast<const uint32_t *>(pc);
            if ((insn & 0x9f000000u) == 0x90000000u) {
                // ADRP Xd, #imm
                uint32_t rd = insn & 0x1fu;
                auto imm = static_cast<int64_t>((((insn >> 5) & 0x7ffffu) << 2) | ((insn >> 29) & 0x3u));
                if (imm & 0x100000) imm -= 0x200000;
                adrpPage[rd] = static_cast<uintptr_t>((pc & ~uintptr_t{0xfff}) + (imm << 12));
                hasPage[rd] = true;
            } else if ((insn & 0x9f000000u) == 0x10000000u) {
                // ADR Xd, #imm
                auto imm = static_cast<int64_t>((((insn >> 5) & 0x7ffffu) << 2) | ((insn >> 29) & 0x3u));
                if (imm & 0x100000) imm -= 0x200000;
                if (static_cast<uintptr_t>(static_cast<int64_t>(pc) + imm) == target) {
                    return true;
                }
            } else if ((insn & 0xffc00000u) == 0x91000000u) {
                // ADD Xd, Xn, #imm12 (unshifted)
                uint32_t rn = (insn >> 5) & 0x1fu;
                uint32_t imm12 = (insn >> 10) & 0xfffu;
                if (hasPage[rn] && adrpPage[rn] + imm12 == target) {
                    return true;
                }
            }
        }
        return false;
    }

    bool findUniqueSlotByAnchor(const LibraryImage &lib, const VtableInfo &vt, const char *anchorStr, size_t *slotOut) {
        auto anchors = findExactCString(lib, anchorStr);
        if (anchors.empty()) return false;

        std::vector<uintptr_t> sortedFns = vt.slots;
        std::sort(sortedFns.begin(), sortedFns.end());
        sortedFns.erase(std::unique(sortedFns.begin(), sortedFns.end()), sortedFns.end());

        size_t matchCount = 0;
        size_t matchedIdx = 0;
        for (size_t i = 0; i < vt.slots.size(); ++i) {
            uintptr_t fn = vt.slots[i];
            uintptr_t upper = nextHigherFunction(sortedFns, fn, fn + 256u * 4u);
            for (uintptr_t anchor: anchors) {
                if (functionRefsAddress(lib, fn, upper, anchor)) {
                    matchedIdx = i;
                    ++matchCount;
                    break;
                }
            }
        }
        if (matchCount != 1) return false;
        *slotOut = matchedIdx;
        return true;
    }

    bool isUnconditionalBranch(uint32_t insn, uintptr_t pc, uintptr_t *destOut) {
        if ((insn >> 26) != 0x05u) return false;  // B imm26
        auto imm = static_cast<int64_t>(insn & 0x03ffffffu);
        if (imm & 0x02000000) imm -= 0x04000000;
        if (destOut != nullptr) {
            *destOut = static_cast<uintptr_t>(static_cast<int64_t>(pc) + (imm << 2));
        }
        return true;
    }

    bool isBranchLink(uint32_t insn, uintptr_t pc, uintptr_t *destOut) {
        if ((insn >> 26) != 0x25u) return false;  // BL imm26
        auto imm = static_cast<int64_t>(insn & 0x03ffffffu);
        if (imm & 0x02000000) imm -= 0x04000000;
        if (destOut != nullptr) {
            *destOut = static_cast<uintptr_t>(static_cast<int64_t>(pc) + (imm << 2));
        }
        return true;
    }

    uintptr_t followLeadingThunk(const LibraryImage &lib, uintptr_t fn, bool *wasThunk) {
        if (wasThunk != nullptr) *wasThunk = false;
        if (!lib.isInExec(fn)) return fn;
        uintptr_t segEnd = lib.execEndFor(fn);
        uintptr_t pc = fn;
        // Skip optional leading BTI / NOP / PACIASP landing pad.
        for (int i = 0; i < 2 && pc + 4 <= segEnd; ++i) {
            uint32_t insn = *reinterpret_cast<const uint32_t *>(pc);
            if ((insn & 0xffffff3fu) == 0xd503241fu || insn == 0xd503201fu || insn == 0xd503233fu) {
                pc += 4;
            } else {
                break;
            }
        }
        if (pc + 4 <= segEnd) {
            uintptr_t dest = 0;
            uint32_t insn = *reinterpret_cast<const uint32_t *>(pc);
            if (isUnconditionalBranch(insn, pc, &dest) && lib.isInExec(dest)) {
                if (wasThunk != nullptr) *wasThunk = true;
                return dest;
            }
        }
        return fn;
    }

    // Verifies the function reads ARM64 indirect-result register x8 (used for returning std::string by value).
    bool functionUsesSretX8(const LibraryImage &lib, uintptr_t fn) {
        uintptr_t target = followLeadingThunk(lib, fn, nullptr);
        if (!lib.isInExec(target)) return false;
        uintptr_t limit = std::min(lib.execEndFor(target), target + 24u * 4u);

        for (uintptr_t pc = target; pc + 4 <= limit; pc += 4) {
            uint32_t insn = *reinterpret_cast<const uint32_t *>(pc);
            // MOV Xd, X8  (ORR Xd, XZR, X8)
            if ((insn & 0xffffffe0u) == 0xaa0803e0u) return true;
            // ADD Xd, X8, #imm12
            if ((insn & 0xffc003e0u) == 0x91000100u) return true;
            // STRB/STRH/STR (unsigned offset) with base X8
            if ((insn & 0x3fc00000u) == 0x39000000u && ((insn >> 5) & 0x1fu) == 8u) return true;
            // STURB/STURH/STUR with base X8
            if ((insn & 0x3fe00c00u) == 0x38000000u && ((insn >> 5) & 0x1fu) == 8u) return true;
            // STP with base X8
            if ((insn & 0x3e400000u) == 0x28000000u && ((insn >> 5) & 0x1fu) == 8u) return true;
            // RET ends the function early
            if (insn == 0xd65f03c0u) break;
        }
        return false;
    }

    // Scans a short instruction sequence for
    //   ldr xA, [x0]
    //   ldr xB, [xA, #slot*8]
    bool extractVtableSlotFromVcall(const LibraryImage &lib, uintptr_t start, size_t maxInsns, size_t *slotOut) {
        if (!lib.isInExec(start)) return false;
        uintptr_t limit = std::min(lib.execEndFor(start), start + maxInsns * 4u);
        for (uintptr_t pc = start; pc + 8 <= limit; pc += 4) {
            uint32_t i1 = *reinterpret_cast<const uint32_t *>(pc);
            // LDR Xt, [X0, #0]
            if ((i1 & 0xffffffe0u) == 0xf9400000u) {
                uint32_t vtReg = i1 & 0x1fu;
                for (uintptr_t pc2 = pc + 4; pc2 + 4 <= std::min(limit, pc + 16u); pc2 += 4) {
                    uint32_t i2 = *reinterpret_cast<const uint32_t *>(pc2);
                    // LDR Xt2, [vtReg, #imm12*8]
                    if ((i2 & 0xffc00000u) == 0xf9400000u && ((i2 >> 5) & 0x1fu) == vtReg) {
                        uint32_t imm12 = (i2 >> 10) & 0xfffu;
                        if (imm12 > 0 && imm12 < 64) {
                            *slotOut = imm12;
                            return true;
                        }
                    }
                }
            }
        }
        return false;
    }

    // Fallback for DeviceInfoImpl/MiDeviceBase: inspect DeviceModuleImpl::GetBuildRegion()
    bool extractDevInfoSlotFromDevModGetter(const LibraryImage &lib, uintptr_t fn, uintptr_t upper, size_t *slotOut) {
        if (extractVtableSlotFromVcall(lib, fn, 64, slotOut)) return true;
        uintptr_t limit = std::min({lib.execEndFor(fn), upper, fn + 64u * 4u});
        for (uintptr_t pc = fn; pc + 4 <= limit; pc += 4) {
            uint32_t insn = *reinterpret_cast<const uint32_t *>(pc);
            uintptr_t dest = 0;
            if (isBranchLink(insn, pc, &dest) && lib.isInExec(dest)) {
                if (extractVtableSlotFromVcall(lib, dest, 6, slotOut)) return true;
            }
        }
        return false;
    }

}  // namespace

bool VtableRegionHook::ensureResolvedLocked() {
    LibraryImage lib{};
    if (!findLibraryImage(kTargetLib, &lib)) {
        return false;
    }
    if (resolvedBase_ == lib.base) {
        return resolvedOk_;
    }

    resolvedBase_ = lib.base;
    resolvedOk_ = false;
    targets_.clear();

    VtableInfo dmVt{}, diVt{}, mbVt{};
    bool hasDm = findPrimaryVtable(lib, kRttiDeviceModuleImpl, &dmVt);
    bool hasDi = findPrimaryVtable(lib, kRttiDeviceInfoImpl, &diVt);
    bool hasMb = findPrimaryVtable(lib, kRttiMiDeviceBase, &mbVt);

    if (!hasDm || !hasDi) {
        logWarn("native hook (os4-vtable): RTTI vtable lookup failed (DeviceModuleImpl=%d DeviceInfoImpl=%d MiDeviceBase=%d)",
                hasDm ? 1 : 0, hasDi ? 1 : 0, hasMb ? 1 : 0);
        return false;
    }

    // Locate DeviceModuleImpl::GetBuildRegion() as slot + 1 after GetDeviceRegion().
    size_t dmRegionSlot = 0;
    if (!findUniqueSlotByAnchor(lib, dmVt, kAnchorDevModGetRegion, &dmRegionSlot) ||
        dmRegionSlot + 1 >= dmVt.slots.size()) {
        logWarn("native hook (os4-vtable): failed to anchor DeviceModuleImpl::GetDeviceRegion");
        return false;
    }

    size_t dmBuildSlot = dmRegionSlot + 1;
    uintptr_t dmBuildFn = dmVt.slots[dmBuildSlot];
    if (!functionUsesSretX8(lib, dmBuildFn)) {
        logWarn("native hook (os4-vtable): DeviceModuleImpl slot %zu (%p) does not look like std::string getter",
                dmBuildSlot, reinterpret_cast<void *>(dmBuildFn));
        return false;
    }

    std::vector<uintptr_t> dmSorted = dmVt.slots;
    std::sort(dmSorted.begin(), dmSorted.end());
    dmSorted.erase(std::unique(dmSorted.begin(), dmSorted.end()), dmSorted.end());
    uintptr_t dmUpper = nextHigherFunction(dmSorted, dmBuildFn, dmBuildFn + 256u * 4u);

    bool dmWasThunk = false;
    followLeadingThunk(lib, dmBuildFn, &dmWasThunk);
    bool dmSafeInline = !dmWasThunk && (dmUpper >= dmBuildFn + 16u);

    targets_.push_back({
                               reinterpret_cast<void **>(dmVt.base + dmBuildSlot * sizeof(void *)),
                               reinterpret_cast<void *>(dmBuildFn),
                               dmSafeInline,
                               "DeviceModuleImpl::GetBuildRegion",
                       });

    // Locate DeviceInfoImpl / MiDeviceBase::GetBuildRegion().
    size_t diBuildSlot = 0;
    bool foundDiSlot = false;
    size_t diRegionSlot = 0;
    if ((findUniqueSlotByAnchor(lib, diVt, kAnchorDevInfoGetGlobalRegion, &diRegionSlot) ||
         findUniqueSlotByAnchor(lib, diVt, kAnchorRoMiuiRegion, &diRegionSlot)) &&
        diRegionSlot + 1 < diVt.slots.size() &&
        functionUsesSretX8(lib, diVt.slots[diRegionSlot + 1])) {
        diBuildSlot = diRegionSlot + 1;
        foundDiSlot = true;
    } else if (extractDevInfoSlotFromDevModGetter(lib, dmBuildFn, dmUpper, &diBuildSlot) &&
               diBuildSlot < diVt.slots.size() &&
               functionUsesSretX8(lib, diVt.slots[diBuildSlot])) {
        foundDiSlot = true;
    }

    if (!foundDiSlot) {
        logWarn("native hook (os4-vtable): failed to locate DeviceInfoImpl::GetBuildRegion slot");
        return false;
    }

    // DeviceInfoImpl/MiDeviceBase::GetBuildRegion is a 4-byte tail-call stub right before ~MiDeviceBase()
    targets_.push_back({
                               reinterpret_cast<void **>(diVt.base + diBuildSlot * sizeof(void *)),
                               reinterpret_cast<void *>(diVt.slots[diBuildSlot]),
                               false,
                               "DeviceInfoImpl::GetBuildRegion",
                       });

    if (hasMb && diBuildSlot < mbVt.slots.size() && functionUsesSretX8(lib, mbVt.slots[diBuildSlot])) {
        targets_.push_back({
                                   reinterpret_cast<void **>(mbVt.base + diBuildSlot * sizeof(void *)),
                                   reinterpret_cast<void *>(mbVt.slots[diBuildSlot]),
                                   false,
                                   "MiDeviceBase::GetBuildRegion",
                           });
    } else {
        logWarn("native hook (os4-vtable): MiDeviceBase::GetBuildRegion slot unavailable (hasMb=%d slots=%zu)",
                hasMb ? 1 : 0, mbVt.slots.size());
    }

    logInfo("native hook (os4-vtable): resolved dynamically (base=%p, DeviceModuleImpl[%zu], DeviceInfoImpl[%zu])",
            reinterpret_cast<void *>(lib.base), dmBuildSlot, diBuildSlot);
    resolvedOk_ = true;
    return true;
}

bool VtableRegionHook::available() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (installed_) return true;
    return ensureResolvedLocked();
}

bool VtableRegionHook::install() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (installed_) return true;
    if (!ensureResolvedLocked()) return false;

    size_t patchedCount = 0;
    for (const auto &target: targets_) {
        bool vtableOk = patchVtableSlot(
                target.slotPtr,
                reinterpret_cast<void *>(fakeBuildRegion),
                target.label);
        bool inlineOk = false;
        if (target.safeToInlineHook) {
            inlineOk = hookOnce(
                    target.origFn,
                    reinterpret_cast<void *>(fakeBuildRegion),
                    target.label);
        }
        if (vtableOk || inlineOk) {
            ++patchedCount;
        }
    }

    installed_ = patchedCount == targets_.size() && patchedCount > 0;
    return installed_;
}
