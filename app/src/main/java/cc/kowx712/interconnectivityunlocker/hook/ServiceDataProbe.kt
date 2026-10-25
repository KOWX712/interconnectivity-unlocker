package cc.kowx712.interconnectivityunlocker.hook

import android.util.Log
import io.github.libxposed.api.XposedModule

class ServiceDataProbe(
    module: XposedModule,
    classLoader: ClassLoader,
) : BaseHook(module, classLoader) {

    private val fixNames = setOf("cast", "synergy", "car-cast")

    fun install() {
        for (clsName in listOf(
            "com.xiaomi.continuity.networking.service.DevRepoNative",
            "com.xiaomi.continuity.networking.service.NetworkingServiceImpl",
            "com.xiaomi.continuity.networking.service.DevRepoNativeWrapper",
        )) {
            tryHook("$clsName.addServiceInfo") {
                val cls = findClass(clsName)
                val targets = cls.declaredMethods.filter { it.name == "addServiceInfo" }
                if (targets.isEmpty()) {
                    throw NoSuchMethodException("addServiceInfo not found in $clsName")
                }
                for (m in targets) {
                    hook(m).intercept { chain ->
                        for (arg in chain.args) {
                            val name = runCatching {
                                arg?.javaClass?.getMethod("getServiceName")?.invoke(arg)
                            }.getOrNull() ?: continue
                            val data = runCatching {
                                arg.javaClass.getMethod("getServiceData").invoke(arg) as? ByteArray
                            }.getOrNull()
                            var patched = false
                            if (name in fixNames && data != null && data.size >= 4) {
                                val before = data[3].toInt() and 0xFF
                                data[3] = (before or 0x20).toByte()
                                patched = before != (before or 0x20)
                            }
                            Log.i(
                                TAG,
                                "svc: name=$name data=" +
                                        (data?.joinToString("") { "%02x".format(it) } ?: "null") +
                                        (if (patched) " (bit5 set)" else ""),
                            )
                        }
                        chain.proceed()
                    }
                }
            }
        }
    }
}
