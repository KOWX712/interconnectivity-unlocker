package cc.kowx712.interconnectivityunlocker

import android.util.Log
import io.github.libxposed.api.XposedModule
import io.github.libxposed.api.XposedModuleInterface.ModuleLoadedParam
import io.github.libxposed.api.XposedModuleInterface.PackageReadyParam

class ModuleMain : XposedModule() {
    override fun onModuleLoaded(param: ModuleLoadedParam) {
        log(Log.INFO, TAG, "loaded in ${param.processName}, api=$apiVersion")
    }

    override fun onPackageReady(param: PackageReadyParam) {
    }

    companion object {
        private const val TAG = "InterconnectivityUnlocker"
    }
}
