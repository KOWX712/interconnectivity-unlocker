#include "region_hook.h"

#include <android/log.h>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
#include <vector>

#define LOG_TAG "InterconnectivityUnlocker"

HookFunType g_hookFunc = nullptr;
UnhookFunType g_unhookFunc = nullptr;
RegionState g_region;

void RegionState::set(const char *region) {
    if (region == nullptr) return;
    std::lock_guard<std::mutex> lock(mutex);
    strncpy(value, region, sizeof(value) - 1);
    value[sizeof(value) - 1] = '\0';
}

bool RegionState::isCn() const {
    std::lock_guard<std::mutex> lock(mutex);
    return strcmp(value, "cn") == 0;
}

extern "C" uint32_t fakeRegionEnum(void *self) {
    (void) self;
    return g_region.isCn() ? 1u : 2u;
}

extern "C" void fakeBuildRegion() {
    void *sret;
    __asm__ volatile("mov %0, x8" : "=r"(sret));
    if (sret == nullptr) return;

    g_region.mutex.lock();
    const char *src = strcmp(g_region.value, "cn") == 0 ? "cn" : "global";
    size_t n = strlen(src);
    auto *p = static_cast<unsigned char *>(sret);
    p[0] = static_cast<unsigned char>(n << 1);
    memcpy(p + 1, src, n + 1);
    g_region.mutex.unlock();
}

void RegionHook::logInfo(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    __android_log_vprint(ANDROID_LOG_INFO, LOG_TAG, fmt, args);
    va_end(args);
}

void RegionHook::logWarn(const char *fmt, ...) {
    va_list args;
    va_start(args, fmt);
    __android_log_vprint(ANDROID_LOG_WARN, LOG_TAG, fmt, args);
    va_end(args);
}

bool RegionHook::hookOnce(void *fn, void *replacement, const char *what) {
    if (fn == nullptr || g_hookFunc == nullptr) return false;

    static std::vector<void *> hooked;
    for (void *done: hooked) {
        if (done == fn) return true;
    }

    void *backup = nullptr;
    if (g_hookFunc(fn, replacement, &backup) != 0) {
        logWarn("native hook failed: %s", what);
        return false;
    }
    hooked.push_back(fn);
    logInfo("native hook: %s -> region enum/string from module target", what);
    return true;
}

struct LibLookup {
    const char *namePart{};
    uintptr_t base = 0;
    uintptr_t end = 0;
    uintptr_t textStart = 0;
    uintptr_t textEnd = 0;
};

static int libraryCallback(struct dl_phdr_info *info, size_t, void *data) {
    auto *lookup = static_cast<LibLookup *>(data);
    if (info->dlpi_name == nullptr ||
        strstr(info->dlpi_name, lookup->namePart) == nullptr) {
        return 0;
    }

    auto base = static_cast<uintptr_t>(info->dlpi_addr);
    for (int i = 0; i < info->dlpi_phnum; ++i) {
        const ElfW(Phdr) &ph = info->dlpi_phdr[i];
        if (ph.p_type != PT_LOAD) continue;
        uintptr_t start = base + static_cast<uintptr_t>(ph.p_vaddr);
        uintptr_t end = start + static_cast<uintptr_t>(ph.p_memsz);
        if (lookup->base == 0 || start < lookup->base) lookup->base = start;
        if (end > lookup->end) lookup->end = end;
        if ((ph.p_flags & PF_X) != 0) {
            if (lookup->textStart == 0 || start < lookup->textStart) {
                lookup->textStart = start;
            }
            if (end > lookup->textEnd) lookup->textEnd = end;
        }
    }
    return 1;
}

bool findLibraryBase(const char *namePart, uintptr_t *base, uintptr_t *end, uintptr_t *textStart, uintptr_t *textEnd) {
    LibLookup lookup{namePart};
    dl_iterate_phdr(libraryCallback, &lookup);
    if (lookup.base == 0) return false;
    if (base != nullptr) *base = lookup.base;
    if (end != nullptr) *end = lookup.end;
    if (textStart != nullptr) *textStart = lookup.textStart;
    if (textEnd != nullptr) *textEnd = lookup.textEnd;
    return true;
}
