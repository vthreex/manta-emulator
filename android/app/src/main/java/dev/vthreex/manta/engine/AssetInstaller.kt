package dev.vthreex.manta.engine

import android.content.Context
import org.json.JSONObject
import java.io.File

/**
 * Unpacks assets/manta/root (firmware, save state, policy files, keymaps, DTV clips: the same tree as the browser build's file system) into
 * filesDir/manta/<version>/root once per content version. The native emulator reads plain files from there with relative paths.
 */
class AssetInstaller(private val context: Context) {
    data class Profile(val args: List<String>, val version: String, val files: Map<String, Long>)

    val profile: Profile by lazy {
        val json = JSONObject(context.assets.open("manta/profile.json").bufferedReader().use { it.readText() })
        val a = json.getJSONArray("args")
        val f = json.getJSONObject("files")
        Profile(
            args = (0 until a.length()).map { a.getString(it) },
            version = json.getString("version"),
            files = f.keys().asSequence().associateWith { f.getLong(it) },
        )
    }

    val base: File get() = File(context.filesDir, "manta")
    val root: File get() = File(base, "${profile.version}/root")

    fun installed(): Boolean = File(root, ".complete").exists()

    /** Copies every file; [progress] gets (bytes done, bytes total). Older versions are deleted. */
    fun install(progress: (Long, Long) -> Unit) {
        if (installed()) return
        base.listFiles()?.filter { it.isDirectory && it.name != profile.version }?.forEach { it.deleteRecursively() }
        val total = profile.files.values.sum()
        var done = 0L
        val buf = ByteArray(1 shl 20)
        for ((path, _) in profile.files) {
            val out = File(root, path)
            out.parentFile?.mkdirs()
            context.assets.open("manta/root/$path").use { input ->
                out.outputStream().use { o ->
                    while (true) {
                        val n = input.read(buf)
                        if (n <= 0) break
                        o.write(buf, 0, n)
                        done += n
                        progress(done, total)
                    }
                }
            }
        }
        File(root, ".complete").writeText(profile.version)
    }
}
