package cc.kowx712.interconnectivityunlocker.hook

import android.util.Log
import io.github.libxposed.api.XposedModule

class NativeRegionShim(
    module: XposedModule,
    classLoader: ClassLoader,
    private val wireTarget: String,
) : BaseHook(module, classLoader) {

    fun install() {
        try {
            System.loadLibrary(LIB_NAME)
            log(Log.INFO, "native shim loaded")
            runCatching { nativeSetTarget(wireTarget) }
            Log.i(TAG, "wire region target -> $wireTarget")
        } catch (t: Throwable) {
            log(Log.WARN, "native shim load failed, emit-side region stays unpatched", t)
        }
    }

    companion object {
        private const val LIB_NAME = "region_shim"

        @JvmStatic
        private external fun nativeSetTarget(region: String)
    }
}
