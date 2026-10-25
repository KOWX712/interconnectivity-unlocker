package cc.kowx712.interconnectivityunlocker.hook

import io.github.libxposed.api.XposedModule

class NfcOneHopHook(
    module: XposedModule,
    classLoader: ClassLoader,
) : BaseHook(module, classLoader) {

    fun install() {
        tryHook("NfcTransportReceiver.boolean(int,int)") {
            val cls = findClass("com.miui.circulate.nfc.relay.NfcTransportReceiver")
            val target = Boolean::class.javaPrimitiveType
            val intType = Int::class.javaPrimitiveType
            val targets = cls.declaredMethods.filter { m ->
                m.returnType == target &&
                        m.parameterCount == 2 &&
                        m.parameterTypes[0] == intType &&
                        m.parameterTypes[1] == intType
            }
            if (targets.isEmpty()) {
                throw NoSuchMethodException("no boolean(int,int) method in NfcTransportReceiver")
            }
            for (m in targets) {
                hook(m).intercept { _ -> true }
            }
        }
    }
}
