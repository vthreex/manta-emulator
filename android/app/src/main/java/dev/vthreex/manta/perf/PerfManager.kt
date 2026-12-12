package dev.vthreex.manta.perf

import android.content.Context
import android.os.Build
import android.os.PerformanceHintManager
import dev.vthreex.manta.engine.MantaNative
import java.io.File
import java.util.concurrent.TimeUnit

enum class PerfMode { STANDARD, ADB, ROOT }

/**
 * Performance helpers for the guest thread. Everything in STANDARD works without root or ADB:
 *  - pin the guest thread to the fastest CPU cores (sched_setaffinity on our own thread),
 *  - an Android performance hint session (API 31+) telling the scheduler the thread has a 16 ms frame budget, so it boosts clocks early,
 *  - the window's sustained performance mode where the device supports it (set by the activity).
 * ADB mode only adds commands the user runs once from a computer (fixed performance mode, game mode); the app cannot run them itself.
 * ROOT mode runs the same commands through `su`, sets the CPU governor to performance and renices the guest thread; [revertRoot] undoes them.
 */
class PerfManager(private val context: Context, private val mode: PerfMode, private val pinBigCores: Boolean, private val hint: Boolean) {
    private var session: PerformanceHintManager.Session? = null
    val notes = mutableListOf<String>()

    fun onGuestThread(tid: Int) {
        if (pinBigCores) {
            val mask = bigCoreMask()
            if (mask != 0L && MantaNative.nativePinThread(mask)) notes += "guest thread pinned to CPUs ${maskToList(mask)}"
            else notes += "core pinning not available"
        }
        if (hint && Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
            val m = context.getSystemService(PerformanceHintManager::class.java)
            session = runCatching { m?.createHintSession(intArrayOf(tid), TimeUnit.MILLISECONDS.toNanos(16)) }.getOrNull()
            notes += if (session != null) "performance hint session active" else "performance hints not supported here"
        }
        if (mode == PerfMode.ROOT) {
            val r = Root.run(rootTweaks(tid))
            notes += if (r.ok) "root tweaks applied" else "root tweaks failed: ${r.output.take(200)}"
        }
    }

    fun reportWork(nanos: Long) {
        session?.let { runCatching { it.reportActualWorkDuration(nanos) } }
    }

    companion object {
        val ADB_COMMANDS: List<Pair<String, String>> = listOf(
            "Lock clocks at a sustainable level (Android 12+, device must support it)" to "adb shell cmd power set-fixed-performance-mode-enabled true",
            "Game mode: performance for this app (Android 13+)" to "adb shell cmd game mode performance dev.vthreex.manta",
            "Keep the app out of battery restrictions" to "adb shell cmd deviceidle whitelist +dev.vthreex.manta",
        )
        val ADB_REVERT: List<String> = listOf(
            "adb shell cmd power set-fixed-performance-mode-enabled false",
            "adb shell cmd game mode standard dev.vthreex.manta",
            "adb shell cmd deviceidle whitelist -dev.vthreex.manta",
        )

        fun rootTweaks(tid: Int): String = buildString {
            append("for g in /sys/devices/system/cpu/cpufreq/policy*/scaling_governor; do ")
            append("f=/data/local/tmp/manta-gov-\$(basename \$(dirname \$g)); [ -f \$f ] || cat \"\$g\" > \$f 2>/dev/null; echo performance > \"\$g\" 2>/dev/null; done; ")
            append("cmd power set-fixed-performance-mode-enabled true 2>/dev/null; ")
            append("cmd game mode performance dev.vthreex.manta 2>/dev/null; ")
            append("renice -n -15 -p $tid 2>/dev/null; true")
        }

        fun revertRoot(): Root.Result = Root.run(buildString {
            append("for g in /sys/devices/system/cpu/cpufreq/policy*/scaling_governor; do ")
            append("f=/data/local/tmp/manta-gov-\$(basename \$(dirname \$g)); [ -f \$f ] && cat \$f > \"\$g\" && rm \$f; done; ")
            append("cmd power set-fixed-performance-mode-enabled false 2>/dev/null; cmd game mode standard dev.vthreex.manta 2>/dev/null; true")
        })

        /** CPUs whose max frequency is the highest on the device (the "big"/"prime" cluster), as a bit mask. Readable without root. */
        fun bigCoreMask(): Long {
            val freqs = (0 until Runtime.getRuntime().availableProcessors().coerceAtMost(63)).associateWith { cpu ->
                runCatching { File("/sys/devices/system/cpu/cpu$cpu/cpufreq/cpuinfo_max_freq").readText().trim().toLong() }.getOrDefault(0L)
            }
            val max = freqs.values.maxOrNull() ?: 0L
            if (max == 0L) return 0L
            // the top cluster, plus the next one if the top is a single prime core (the guest thread is one thread, but its helper work is not)
            val sorted = freqs.values.filter { it > 0 }.distinct().sortedDescending()
            val keep = if (freqs.values.count { it == max } == 1 && sorted.size > 1) setOf(sorted[0], sorted[1]) else setOf(max)
            return freqs.filter { it.value in keep }.keys.fold(0L) { m, c -> m or (1L shl c) }
        }

        fun maskToList(mask: Long) = (0 until 64).filter { mask and (1L shl it) != 0L }.joinToString(",")

        fun describeCpus(): String {
            val n = Runtime.getRuntime().availableProcessors()
            val freqs = (0 until n).map { cpu ->
                runCatching { File("/sys/devices/system/cpu/cpu$cpu/cpufreq/cpuinfo_max_freq").readText().trim().toLong() / 1000 }.getOrDefault(0L)
            }
            return "$n cores · " + freqs.groupingBy { it }.eachCount().entries.sortedByDescending { it.key }
                .joinToString(" + ") { "${it.value}×${if (it.key > 0) "${it.key} MHz" else "?"}" } + " · " + (Build.SOC_MODEL.takeIf { Build.VERSION.SDK_INT >= 31 && it != Build.UNKNOWN } ?: Build.HARDWARE)
        }
    }
}

object Root {
    data class Result(val ok: Boolean, val output: String)

    fun available(): Boolean = run("id").let { it.ok && it.output.contains("uid=0") }

    fun run(script: String): Result = runCatching {
        val p = ProcessBuilder("su", "-c", script).redirectErrorStream(true).start()
        val out = p.inputStream.bufferedReader().readText()
        val done = p.waitFor(15, TimeUnit.SECONDS)
        Result(done && p.exitValue() == 0, out)
    }.getOrElse { Result(false, it.message ?: "su not found") }
}
