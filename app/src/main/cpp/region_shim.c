#include <dlfcn.h>
#include <jni.h>
#include <pthread.h>
#include <string.h>

#include <android/log.h>

#define LOG_TAG "InterconnectivityUnlocker"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGW(...) __android_log_print(ANDROID_LOG_WARN, LOG_TAG, __VA_ARGS__)

#define TARGET_MAX 92

typedef int (*HookFunType)(void *func, void *replace, void **backup);

typedef int (*UnhookFunType)(void *func);

typedef void (*NativeOnModuleLoaded)(const char *name, void *handle);

typedef struct {
    uint32_t version;
    HookFunType hook_func;
    UnhookFunType unhook_func;
} NativeAPIEntries;

static HookFunType g_hook_func = NULL;

static char g_target[TARGET_MAX] = "cn";
static pthread_mutex_t g_target_lock = PTHREAD_MUTEX_INITIALIZER;

static void hook_region_getters(void *handle);

static void fake_build_region(void);

static void on_library_loaded(const char *name, void *handle) {
    (void) name;
    hook_region_getters(handle);
}

static int fake_region_enum(void *self) {
    (void) self;
    pthread_mutex_lock(&g_target_lock);
    int is_cn = strcmp(g_target, "cn") == 0;
    pthread_mutex_unlock(&g_target_lock);
    return is_cn ? 1 : 2;
}

static void hook_region_getters(void *handle) {
    if (g_hook_func == NULL) {
        return;
    }
    static const char *enum_syms[] = {
            "_ZN4lyra8identity13device_module16DeviceModuleImpl15GetDeviceRegionEv",
            "_ZN4lyra8identity13device_module12MiDeviceBase15GetDeviceRegionEv",
            "_ZN4lyra8identity13device_module14DeviceInfoImpl15GetDeviceRegionEv",
            "_ZN4lyra8identity13device_module14DeviceInfoImpl21GetGlobalDeviceRegionEv",
    };
    static const char *string_syms[] = {
            "_ZN4lyra8identity13device_module12MiDeviceBase14GetBuildRegionEv",
            "_ZN4lyra8identity13device_module16DeviceModuleImpl14GetBuildRegionEv",
            "_ZNK4lyra10continuity10networking22TrustedDeviceInfoInner14GetBuildRegionEv",
    };
    for (size_t i = 0; i < sizeof(enum_syms) / sizeof(enum_syms[0]); i++) {
        void *target = dlsym(handle, enum_syms[i]);
        if (target == NULL) {
            target = dlsym(RTLD_DEFAULT, enum_syms[i]);
        }
        if (target != NULL) {
            void *backup = NULL;
            if (g_hook_func(target, (void *) fake_region_enum, &backup) == 0) {
                LOGI("native hook: %s -> region enum from module target", enum_syms[i]);
            }
        }
    }
    for (size_t i = 0; i < sizeof(string_syms) / sizeof(string_syms[0]); i++) {
        void *target = dlsym(handle, string_syms[i]);
        if (target == NULL) {
            target = dlsym(RTLD_DEFAULT, string_syms[i]);
        }
        if (target != NULL) {
            void *backup = NULL;
            if (g_hook_func(target, (void *) fake_build_region, &backup) == 0) {
                LOGI("native hook: %s -> build region string from module target", string_syms[i]);
            }
        }
    }
}

static void fake_build_region(void) {
    void *sret;
    __asm__ volatile("mov %0, x8" : "=r"(sret));
    if (sret == NULL) {
        return;
    }
    pthread_mutex_lock(&g_target_lock);
    const char *src = strcmp(g_target, "cn") == 0 ? "cn" : "global";
    size_t n = strlen(src);
    unsigned char *p = (unsigned char *) sret;
    p[0] = (unsigned char) (n << 1);
    memcpy(p + 1, src, n + 1);
    pthread_mutex_unlock(&g_target_lock);
}

static void native_set_target(JNIEnv *env, jclass clazz, jstring target) {
    (void)clazz;
    if (target == NULL) {
        return;
    }
    const char *region = (*env)->GetStringUTFChars(env, target, NULL);
    if (region != NULL) {
        pthread_mutex_lock(&g_target_lock);
        strncpy(g_target, region, TARGET_MAX - 1);
        g_target[TARGET_MAX - 1] = '\0';
        pthread_mutex_unlock(&g_target_lock);
        (*env)->ReleaseStringUTFChars(env, target, region);
    }
}

static const JNINativeMethod g_methods[] = {
        {"nativeSetTarget", "(Ljava/lang/String;)V", (void *) native_set_target},
};

JNIEXPORT jint JNI_OnLoad(JavaVM *vm, void *reserved) {
    (void) reserved;
    LOGI("region shim loaded");

    JNIEnv *env = NULL;
    if ((*vm)->GetEnv(vm, (void **) &env, JNI_VERSION_1_6) == JNI_OK && env != NULL) {
        jclass cls = (*env)->FindClass(env, "cc/kowx712/interconnectivityunlocker/hook/NativeRegionShim");
        if (cls != NULL) {
            if ((*env)->RegisterNatives(env, cls, g_methods, (int) (sizeof(g_methods) / sizeof(g_methods[0]))) != 0) {
                LOGW("native method registration failed");
            }
        } else {
            LOGW("NativeRegionShim not found for native registration");
        }
    }
    return JNI_VERSION_1_6;
}

__attribute__((visibility("default"), used))
NativeOnModuleLoaded native_init(const NativeAPIEntries *entries) {
    if (entries != NULL && entries->hook_func != NULL) {
        g_hook_func = entries->hook_func;
        hook_region_getters(RTLD_DEFAULT);
    } else {
        LOGW("native hook: no hook_func in entries");
    }
    return on_library_loaded;
}
