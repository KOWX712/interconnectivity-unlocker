#include "region_hook.h"

#include <android/log.h>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dlfcn.h>
#include <link.h>
#include <sys/mman.h>
#include <unistd.h>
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

LibCxxShortString fakeBuildRegion(void *self) {
    (void) self;
    LibCxxShortString out{};

    g_region.mutex.lock();
    const char *src = strcmp(g_region.value, "cn") == 0 ? "cn" : "global";
    size_t n = strlen(src);
    out.data[0] = static_cast<unsigned char>(n << 1);
    memcpy(out.data + 1, src, n + 1);
    g_region.mutex.unlock();
    return out;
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

    static std::mutex hookMutex;
    static std::vector<void *> hooked;
    std::lock_guard<std::mutex> lock(hookMutex);

    for (void *done: hooked) {
        if (done == fn) return true;
    }

    void *backup = nullptr;
    if (g_hookFunc(fn, replacement, &backup) != 0) {
        logWarn("native hook failed: %s", what);
        return false;
    }
    hooked.push_back(fn);
    logInfo("native hook (inline): %s @ %p -> region from module target", what, fn);
    return true;
}

bool RegionHook::patchVtableSlot(void **slot, void *replacement, const char *what) {
    if (slot == nullptr || replacement == nullptr) return false;

    static std::mutex patchMutex;
    std::lock_guard<std::mutex> lock(patchMutex);

    void *current = __atomic_load_n(slot, __ATOMIC_ACQUIRE);
    if (current == replacement) return true;

    long rawPageSize = sysconf(_SC_PAGESIZE);
    auto pageSize = static_cast<uintptr_t>(rawPageSize > 0 ? rawPageSize : 4096);
    auto slotAddr = reinterpret_cast<uintptr_t>(slot);
    uintptr_t pageStart = slotAddr & ~(pageSize - 1);
    uintptr_t pageEnd = ((slotAddr + sizeof(void *) - 1) & ~(pageSize - 1)) + pageSize;
    auto len = static_cast<size_t>(pageEnd - pageStart);

    if (mprotect(reinterpret_cast<void *>(pageStart), len, PROT_READ | PROT_WRITE) != 0) {
        logWarn("native hook (vtable): mprotect RW failed for %s (errno=%d)", what, errno);
        return false;
    }

    __atomic_store_n(slot, replacement, __ATOMIC_RELEASE);

    if (mprotect(reinterpret_cast<void *>(pageStart), len, PROT_READ) != 0) {
        logWarn("native hook (vtable): mprotect RO restore failed for %s (errno=%d)", what, errno);
    }

    logInfo("native hook (vtable): %s (slot=%p, orig=%p) -> region from module target", what, slot, current);
    return true;
}

bool LibraryImage::isInExec(uintptr_t addr) const {
    for (const auto &seg: execSegments) {
        if (addr >= seg.start && addr < seg.end) return true;
    }
    return false;
}

uintptr_t LibraryImage::execEndFor(uintptr_t addr) const {
    for (const auto &seg: execSegments) {
        if (addr >= seg.start && addr < seg.end) return seg.end;
    }
    return addr;
}

namespace {

    struct ImageLookup {
        const char *namePart{};
        LibraryImage *out{};
        bool found = false;
    };

    int libraryCallback(struct dl_phdr_info *info, size_t, void *data) {
        auto *lookup = static_cast<ImageLookup *>(data);
        if (info->dlpi_name == nullptr ||
            strstr(info->dlpi_name, lookup->namePart) == nullptr) {
            return 0;
        }

        LibraryImage image{};
        auto base = static_cast<uintptr_t>(info->dlpi_addr);
        std::vector<SegmentRange> allLoads;
        uintptr_t rawRelroStart = 0;
        uintptr_t rawRelroEnd = 0;

        for (int i = 0; i < info->dlpi_phnum; ++i) {
            const ElfW(Phdr) &ph = info->dlpi_phdr[i];
            if (ph.p_type == PT_LOAD) {
                uintptr_t start = base + static_cast<uintptr_t>(ph.p_vaddr);
                uintptr_t end = start + static_cast<uintptr_t>(ph.p_memsz);
                if (image.base == 0 || start < image.base) image.base = start;
                allLoads.push_back({start, end});
                if ((ph.p_flags & (PF_R | PF_W)) == PF_R) {
                    image.roSegments.push_back({start, end});
                }
                if ((ph.p_flags & PF_X) != 0) {
                    image.execSegments.push_back({start, end});
                }
                if ((ph.p_flags & (PF_R | PF_W)) == (PF_R | PF_W)) {
                    image.rwSegments.push_back({start, end});
                }
            } else if (ph.p_type == PT_GNU_RELRO) {
                rawRelroStart = base + static_cast<uintptr_t>(ph.p_vaddr);
                rawRelroEnd = rawRelroStart + static_cast<uintptr_t>(ph.p_memsz);
            }
        }

        if (image.base == 0) return 0;

        if (rawRelroStart != 0 && rawRelroEnd > rawRelroStart) {
            for (const auto &seg: allLoads) {
                if (rawRelroStart >= seg.start && rawRelroStart < seg.end) {
                    image.relroStart = rawRelroStart;
                    image.relroEnd = rawRelroEnd < seg.end ? rawRelroEnd : seg.end;
                    break;
                }
            }
        }

        *lookup->out = std::move(image);
        lookup->found = true;
        return 1;
    }

}  // namespace

bool findLibraryImage(const char *namePart, LibraryImage *out) {
    if (namePart == nullptr || out == nullptr) return false;
    ImageLookup lookup{namePart, out, false};
    dl_iterate_phdr(libraryCallback, &lookup);
    return lookup.found;
}
