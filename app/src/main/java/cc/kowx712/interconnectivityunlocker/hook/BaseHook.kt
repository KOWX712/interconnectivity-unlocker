package cc.kowx712.interconnectivityunlocker.hook

import android.util.Log
import io.github.libxposed.api.XposedModule
import java.lang.reflect.Executable
import java.lang.reflect.Method

abstract class BaseHook(
    protected val module: XposedModule,
    protected val classLoader: ClassLoader,
) {
    protected fun tryHook(target: String, block: () -> Unit) {
        try {
            block()
            log(Log.INFO, "hooked $target")
        } catch (e: ClassNotFoundException) {
            log(Log.WARN, "skip $target: class not found", e)
        } catch (e: NoSuchMethodException) {
            log(Log.WARN, "skip $target: method not found", e)
        } catch (t: Throwable) {
            log(Log.WARN, "skip $target: hook failed", t)
        }
    }

    protected fun hook(method: Executable) = module.hook(method)

    protected fun findClass(className: String): Class<*> =
        Class.forName(className, false, classLoader)

    protected fun findMethod(
        className: String,
        methodName: String,
        vararg parameterTypes: Class<*>,
    ): Method = findClass(className).getDeclaredMethod(methodName, *parameterTypes)

    protected fun log(priority: Int, message: String, throwable: Throwable? = null) {
        if (throwable != null) {
            module.log(priority, TAG, message, throwable)
        } else {
            module.log(priority, TAG, message)
        }
    }

    companion object {
        const val TAG = "InterconnectivityUnlocker"
    }
}
