package cc.kowx712.interconnectivityunlocker

import android.util.Log
import cc.kowx712.interconnectivityunlocker.hook.DevRepoHook
import cc.kowx712.interconnectivityunlocker.hook.RegionPropertyHook
import io.github.libxposed.api.XposedModule
import io.github.libxposed.api.XposedModuleInterface.ModuleLoadedParam
import io.github.libxposed.api.XposedModuleInterface.PackageReadyParam

class ModuleMain : XposedModule() {
    override fun onModuleLoaded(param: ModuleLoadedParam) {
        log(Log.INFO, TAG, "loaded in ${param.processName}, api=$apiVersion")
    }

    override fun onPackageReady(param: PackageReadyParam) {
        when (param.packageName) {
            "com.xiaomi.mi_connect_service",
            "com.xiaomi.mirror",
            "com.milink.service" -> {
                RegionPropertyHook(this, param.classLoader).install()
                DevRepoHook(this, param.classLoader).install()
            }

            else -> return
        }
    }

    companion object {
        private const val TAG = "InterconnectivityUnlocker"
    }
}
