package cc.kowx712.interconnectivityunlocker

import android.annotation.SuppressLint
import android.util.Log
import cc.kowx712.interconnectivityunlocker.hook.DevRepoHook
import cc.kowx712.interconnectivityunlocker.hook.NativeRegionShim
import cc.kowx712.interconnectivityunlocker.hook.NfcOneHopHook
import cc.kowx712.interconnectivityunlocker.hook.RegionPropertyHook
import cc.kowx712.interconnectivityunlocker.hook.ServiceDataProbe
import io.github.libxposed.api.XposedModule
import io.github.libxposed.api.XposedModuleInterface.ModuleLoadedParam
import io.github.libxposed.api.XposedModuleInterface.PackageReadyParam

class ModuleMain : XposedModule() {
    override fun onModuleLoaded(param: ModuleLoadedParam) {
        log(Log.INFO, TAG, "loaded in ${param.processName}, api=$apiVersion")
    }

    override fun onPackageReady(param: PackageReadyParam) {
        val wireTarget = if (realRegionIsCn()) "global" else "cn"
        when (param.packageName) {
            "com.xiaomi.mi_connect_service" -> {
                RegionPropertyHook(this, param.classLoader, wireTarget).install()
                DevRepoHook(this, param.classLoader, wireTarget).install()
                ServiceDataProbe(this, param.classLoader).install()
                NativeRegionShim(this, param.classLoader, wireTarget).install()
            }

            "com.xiaomi.mirror" -> {
                RegionPropertyHook(this, param.classLoader, wireTarget).install()
                NativeRegionShim(this, param.classLoader, wireTarget).install()
            }

            "com.milink.service" -> {
                RegionPropertyHook(this, param.classLoader, wireTarget).install()
                NfcOneHopHook(this, param.classLoader).install()
                NativeRegionShim(this, param.classLoader, wireTarget).install()
            }

            else -> return
        }
    }

    @SuppressLint("PrivateApi")
    private fun realRegionIsCn(): Boolean {
        return try {
            val region = Class.forName("android.os.SystemProperties")
                .getMethod("get", String::class.java)
                .invoke(null, "ro.miui.build.region") as? String
            region != null && region.equals("cn", ignoreCase = true)
        } catch (_: Throwable) {
            false
        }
    }

    companion object {
        private const val TAG = "InterconnectivityUnlocker"
    }
}
