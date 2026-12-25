package zerostream

import com.lagradost.cloudstream3.plugins.BasePlugin
import java.io.File
import java.lang.reflect.Modifier
import java.net.URLClassLoader
import java.util.jar.JarFile

/**
 * Loads one cross-platform extension. Such a jar has no manifest that names
 * the plugin class, so every top-level class is looked at.
 */
fun loadExtension(jar: File) {
    if (!jar.isFile) throw RequestError("The extension file is missing")
    val names = JarFile(jar).use { file ->
        file.entries().asSequence().map { it.name }
            .filter { it.endsWith(".class") && '$' !in it }
            .map { it.removeSuffix(".class").replace('/', '.') }
            // The plugin class is nearly always called ...Plugin or ...Provider.
            .sortedByDescending { it.endsWith("Plugin") }
            .toList()
    }
    val loader = URLClassLoader(arrayOf(jar.toURI().toURL()), BasePlugin::class.java.classLoader)
    var missing: Throwable? = null
    for (name in names) {
        val type = try {
            Class.forName(name, false, loader)
        } catch (e: LinkageError) {
            missing = missing ?: e
            continue
        }
        if (!BasePlugin::class.java.isAssignableFrom(type) || Modifier.isAbstract(type.modifiers)) continue
        val plugin = type.getDeclaredConstructor().newInstance() as BasePlugin
        plugin.filename = jar.absolutePath
        plugin.load()
        return
    }
    throw missing ?: RequestError("There is no CloudStream extension in this file")
}
