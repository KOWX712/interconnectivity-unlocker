#pragma once

#include <cstdint>
#include <mutex>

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

// RegionType (w0): 1 = cn, 2 = global
extern "C" uint32_t fakeRegionEnum(void *self);
// std::string via ARM64 sret pointer in x8
extern "C" void fakeBuildRegion();

class RegionHook {
public:
    explicit RegionHook(const char *label) : label_(label) {}

    virtual ~RegionHook() = default;

    // Short name used in log messages, e.g. "legacy-symbols" or "os4-vtable".
    [[nodiscard]] const char *label() const { return label_; }

    virtual bool available() = 0;

    virtual void install() = 0;

    virtual void onLibraryLoaded(const char * /*name*/, void * /*handle*/) {}

protected:
    static bool hookOnce(void *fn, void *replacement, const char *what);

    static void logInfo(const char *fmt, ...);

    static void logWarn(const char *fmt, ...);

private:
    const char *label_;
};

bool findLibraryBase(const char *namePart, uintptr_t *base, uintptr_t *end, uintptr_t *textStart, uintptr_t *textEnd);
