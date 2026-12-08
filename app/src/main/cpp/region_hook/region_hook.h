#pragma once

#include <cstdint>
#include <mutex>
#include <vector>

using HookFunType = int (*)(void *func, void *replace, void **backup);
using UnhookFunType = int (*)(void *func);

extern HookFunType g_hookFunc;
extern UnhookFunType g_unhookFunc;

struct RegionState {
    void set(const char *region);

    bool isCn() const;

    mutable std::mutex mutex;
    char value[92] = "cn";
};

extern RegionState g_region;

// Matches libc++ ABI v1 std::string (24 bytes, non-trivial destructor so AAPCS64 passes sret in x8).
struct LibCxxShortString {
    unsigned char data[24];

    ~LibCxxShortString() = default;
};

static_assert(sizeof(LibCxxShortString) == 24, "std::string size mismatch");

// RegionType (w0): 1 = cn, 2 = global
extern "C" uint32_t fakeRegionEnum(void *self);

LibCxxShortString fakeBuildRegion(void *self);

struct SegmentRange {
    uintptr_t start = 0;
    uintptr_t end = 0;
};

struct LibraryImage {
    uintptr_t base = 0;
    std::vector<SegmentRange> roSegments;
    std::vector<SegmentRange> execSegments;
    std::vector<SegmentRange> rwSegments;
    uintptr_t relroStart = 0;
    uintptr_t relroEnd = 0;

    [[nodiscard]] bool isInExec(uintptr_t addr) const;

    [[nodiscard]] uintptr_t execEndFor(uintptr_t addr) const;
};

bool findLibraryImage(const char *namePart, LibraryImage *out);

class RegionHook {
public:
    explicit RegionHook(const char *label) : label_(label) {}

    virtual ~RegionHook() = default;

    // Short name used in log messages, e.g. "legacy-symbols" or "os4-vtable".
    [[nodiscard]] const char *label() const { return label_; }

    virtual bool available() = 0;

    virtual bool install() = 0;

    [[nodiscard]] virtual bool isInstalled() const = 0;

protected:
    static bool hookOnce(void *fn, void *replacement, const char *what);

    static bool patchVtableSlot(void **slot, void *replacement, const char *what);

    static void logInfo(const char *fmt, ...);

    static void logWarn(const char *fmt, ...);

private:
    const char *label_;
};
