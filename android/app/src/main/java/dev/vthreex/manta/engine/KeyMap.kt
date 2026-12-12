package dev.vthreex.manta.engine

import android.content.Context

/**
 * The evidence-labelled remote key table (configs/input/ir-keymap.tsv) the emulator itself uses. The app only offers functions present in it
 * (no invented codes) and marks CANDIDATE entries, whose name is a best guess from what the firmware draws, so they read as unproven.
 */
class KeyMap(val entries: Map<String, Entry>) {
    data class Entry(val function: String, val raw: Int, val evidence: String) {
        val candidate: Boolean get() = evidence.startsWith("CANDIDATE", ignoreCase = true)
    }

    operator fun contains(fn: String) = fn in entries
    fun candidate(fn: String) = entries[fn]?.candidate ?: false

    companion object {
        fun load(context: Context): KeyMap = runCatching {
            context.assets.open("manta/root/configs/input/ir-keymap.tsv").bufferedReader().useLines { lines ->
                KeyMap(lines.mapNotNull { line ->
                    val t = line.trim()
                    if (t.isEmpty() || t.startsWith("#")) return@mapNotNull null
                    val parts = t.split('\t', limit = 3)
                    if (parts.size < 2) return@mapNotNull null
                    val raw = parts[1].trim().removePrefix("0x").toIntOrNull(16) ?: return@mapNotNull null
                    Entry(parts[0].trim(), raw, parts.getOrElse(2) { "" }.trim())
                }.associateBy { it.function })
            }
        }.getOrElse { KeyMap(emptyMap()) }
    }
}
