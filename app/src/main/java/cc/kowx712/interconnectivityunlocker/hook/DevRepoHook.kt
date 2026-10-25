package cc.kowx712.interconnectivityunlocker.hook

import io.github.libxposed.api.XposedModule

class DevRepoHook(
    module: XposedModule,
    classLoader: ClassLoader,
    private val regionValue: String,
) : BaseHook(module, classLoader) {

    fun install() {
        tryHook("DevRepoNative.getStringProperty") {
            val regionId = propBuildRegionId()
            val m = findMethod(
                "com.xiaomi.continuity.networking.service.DevRepoNative",
                "getStringProperty",
                String::class.java,
                Int::class.javaPrimitiveType!!,
            )
            hook(m).intercept { chain ->
                if (chain.args[1] == regionId) {
                    regionValue
                } else chain.proceed()
            }
        }
    }

    private fun propBuildRegionId(): Int {
        val cls = findClass("com.xiaomi.continuity.networking.PropertyType")
        val regionConst = cls.enumConstants
            ?.firstOrNull { (it as Enum<*>).name == "PropBuildRegion" }
            ?: throw NoSuchMethodException("PropertyType.PropBuildRegion not found")
        return runCatching { cls.getMethod("toInteger").invoke(regionConst) as Int }
            .getOrDefault((regionConst as Enum<*>).ordinal)
    }
}
