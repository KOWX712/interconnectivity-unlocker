package cc.kowx712.interconnectivityunlocker.hook

import io.github.libxposed.api.XposedInterface
import io.github.libxposed.api.XposedModule

class RegionPropertyHook(
    module: XposedModule,
    classLoader: ClassLoader,
    private val regionValue: String,
) : BaseHook(module, classLoader) {

    fun install() {
        tryHook("android.os.SystemProperties.get(String)") {
            val m = findMethod("android.os.SystemProperties", "get", String::class.java)
            hook(m).intercept { chain -> spoof(chain) }
        }

        tryHook("android.os.SystemProperties.get(String, String)") {
            val m = findMethod(
                "android.os.SystemProperties",
                "get",
                String::class.java,
                String::class.java,
            )
            hook(m).intercept { chain -> spoof(chain) }
        }
    }

    private fun spoof(chain: XposedInterface.Chain): Any? {
        val key = chain.args[0] as? String ?: return chain.proceed()
        return when (key) {
            KEY_BUILD_REGION -> regionValue
            else -> chain.proceed()
        }
    }

    companion object {
        private const val KEY_BUILD_REGION = "ro.miui.build.region"
    }
}
