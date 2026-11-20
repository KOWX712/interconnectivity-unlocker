#include "region_hook.h"

#include "legacy_region_hook.h"
#include "vtable_region_hook.h"

#include <android/log.h>
#include <jni.h>

#include <cstring>
#include <memory>
#include <vector>

#define LOG_TAG "InterconnectivityUnlocker"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

// LSPosed native module ABI
using NativeOnModuleLoaded = void (*)(const char *name, void *handle);

struct NativeAPIEntries {
    uint32_t version;
    HookFunType hook_func;
    UnhookFunType unhook_func;
};

namespace {

    std::vector<std::unique_ptr<RegionHook>> g_hooks;

    void onLibraryLoaded(const char *name, void *handle) {
        for (const auto &hook: g_hooks) {
            hook->onLibraryLoaded(name, handle);
        }
        for (const auto &hook: g_hooks) {
            if (hook->available()) hook->install();
        }
    }

    void nativeSetTarget(JNIEnv *env, jclass clazz, jstring target) {
        (void) clazz;
        if (target == nullptr) return;
        const char *region = env->GetStringUTFChars(target, nullptr);
        if (region != nullptr) {
            g_region.set(region);
            env->ReleaseStringUTFChars(target, region);
        }
    }

    const JNINativeMethod kMethods[] = {
            {"nativeSetTarget", "(Ljava/lang/String;)V", reinterpret_cast<void *>(nativeSetTarget)},
    };

}  // namespace

extern "C" jint JNI_OnLoad(JavaVM *vm, void *reserved) {
    (void) reserved;
    LOGI("region shim loaded");

    JNIEnv *env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void **>(&env), JNI_VERSION_1_6) == JNI_OK && env != nullptr) {
        jclass cls = env->FindClass("cc/kowx712/interconnectivityunlocker/hook/NativeRegionShim");
        if (cls != nullptr) {
            if (env->RegisterNatives(cls, kMethods, 1) != 0) {
                LOGW("native method registration failed");
            }
        } else {
            LOGW("NativeRegionShim not found for native registration");
        }
    }
    return JNI_VERSION_1_6;
}

__attribute__((visibility("default"), used))
extern "C" NativeOnModuleLoaded native_init(const NativeAPIEntries *entries) {
    if (entries == nullptr || entries->hook_func == nullptr) {
        LOGW("native hook: no hook_func in entries");
        return nullptr;
    }

    g_hookFunc = entries->hook_func;
    g_unhookFunc = entries->unhook_func;

    g_hooks.clear();
    g_hooks.emplace_back(new LegacyRegionHook());
    g_hooks.emplace_back(new VtableRegionHook());

    for (const auto &hook: g_hooks) {
        if (hook->available()) {
            LOGI("native hook strategy: %s", hook->label());
            hook->install();
        }
    }
    return onLibraryLoaded;
}
