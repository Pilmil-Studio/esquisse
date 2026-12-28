package fr.pilmil.esquisse.engine

import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import java.io.File
import java.lang.reflect.Modifier

/** Chaque fonction `external` a sa définition C++ avec les mêmes types : un écart ne se verrait sinon qu'à l'exécution. */
class JniContractTest {
    private val source = File("src/main/cpp/jni/esquisse_jni.cpp").readText().replace(Regex("//[^\n]*"), "")

    @Test
    fun engineMethodsMatchTheNativeSource() = assertContract("EsquisseEngine")

    @Test
    fun filesMethodsMatchTheNativeSource() = assertContract("EsquisseFiles")

    private fun assertContract(className: String) {
        // Sans initialiser la classe : son bloc statique charge la bibliothèque native.
        val type = Class.forName("fr.pilmil.esquisse.engine.$className", false, javaClass.classLoader)
        val declared = type.declaredMethods.filter { Modifier.isNative(it.modifiers) }
            .associate { m -> m.name to (m.parameterTypes.map { jniName(it) } to jniName(m.returnType)) }
        assertTrue(declared.isNotEmpty())
        val defined = nativeDefinitions(className)
        for ((name, signature) in declared) assertEquals(name, signature, defined[name])
    }

    private fun nativeDefinitions(className: String): Map<String, Pair<List<String>, String>> {
        val exported = Regex("""JNIEXPORT\s+(\w+)\s+JNICALL\s+Java_fr_pilmil_esquisse_engine_${className}_(\w+)\s*\(([^)]*)\)""")
        val macro = Regex("""ES_JNI\(\s*(\w+)\s*,\s*(\w+)\s*\)\s*\(([^)]*)\)""")
        val found = exported.findAll(source) + if (className == "EsquisseEngine") macro.findAll(source) else emptySequence()
        return found.associate { m ->
            val (returned, name, params) = m.destructured
            name to (params.split(',').drop(2).map { it.trim().removePrefix("const ").substringBefore(' ') } to returned)
        }
    }

    private fun jniName(type: Class<*>): String = when (type) {
        Void.TYPE -> "void"
        java.lang.Long.TYPE -> "jlong"
        Integer.TYPE -> "jint"
        java.lang.Float.TYPE -> "jfloat"
        java.lang.Double.TYPE -> "jdouble"
        java.lang.Boolean.TYPE -> "jboolean"
        String::class.java -> "jstring"
        IntArray::class.java -> "jintArray"
        FloatArray::class.java -> "jfloatArray"
        DoubleArray::class.java -> "jdoubleArray"
        LongArray::class.java -> "jlongArray"
        ByteArray::class.java -> "jbyteArray"
        else -> "jobject"
    }
}
