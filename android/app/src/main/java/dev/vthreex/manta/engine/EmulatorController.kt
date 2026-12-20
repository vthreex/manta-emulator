package dev.vthreex.manta.engine

import android.content.Context
import android.graphics.Bitmap
import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.os.Process
import android.os.SystemClock
import android.view.Surface
import dev.vthreex.manta.perf.PerfManager
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import java.io.File
import java.util.concurrent.ConcurrentLinkedQueue

enum class BootMode {
    /** Takes over the committed NO SIGNAL save state (site/live/state.snap): ready in about a second. */
    QUICK,
    /** Runs the recompiled boot ROM from the reset vector, with the flash the firmware wrote last time (nvram overlay). ~1 min on a phone. */
    COLD,
}

sealed interface EmuState {
    data object Idle : EmuState
    data class Installing(val done: Long, val total: Long) : EmuState
    data class Starting(val mode: BootMode) : EmuState
    data class Running(val mode: BootMode, val paused: Boolean) : EmuState
    data class Stopped(val reason: String) : EmuState
    data class Failed(val message: String) : EmuState
}

data class EmuStats(val mips: Double = 0.0, val fps: Double = 0.0, val dispatches: Double = 0.0, val realtime: Double = 0.0, val pictureShown: Boolean = false)

/**
 * Owns the one machine of this process and the thread that drives it: guest instructions in ~16 ms slices (like the browser worker's 25 ms
 * slices), the newest frame posted to the SurfaceView after each slice, DTV sound to an AudioTrack, remote keys between slices.
 */
object EmulatorController {
    private val _state = MutableStateFlow<EmuState>(EmuState.Idle)
    val state: StateFlow<EmuState> = _state.asStateFlow()
    private val _stats = MutableStateFlow(EmuStats())
    val stats: StateFlow<EmuStats> = _stats.asStateFlow()
    private val _log = MutableStateFlow<List<String>>(emptyList())
    val log: StateFlow<List<String>> = _log.asStateFlow()

    private val keys = ConcurrentLinkedQueue<String>()
    /** A key sequence timed in guest dispatches, not wall-clock: (dispatches after the previous key, function). */
    private class Script(val steps: List<Pair<Double, String>>, val done: () -> Unit)
    private val scripts = ConcurrentLinkedQueue<Script>()
    private var running: Script? = null
    private var runningIndex = 0
    private var runningDue = 0.0
    @Volatile private var paused = false
    @Volatile var soundOn = true
    @Volatile private var thread: Thread? = null
    @Volatile var perf: PerfManager? = null
    private var lastStop = ""
    private var currentMode: BootMode? = null
    private lateinit var installer: AssetInstaller
    private lateinit var appContext: Context

    val root: File get() = installer.root
    fun nvramFile(context: Context) = File(context.filesDir, "nvram.cow")

    fun init(context: Context) {
        if (::installer.isInitialized) return
        appContext = context.applicationContext
        installer = AssetInstaller(appContext)
        MantaNative.logListener = { line ->
            _log.update { (it + line).takeLast(2000) }
            Regex("\"reason\":\\s*\"([^\"]*)\"").find(line)?.let { lastStop = it.groupValues[1] }
            if (line.contains("NATIVE STOP") || line.startsWith("ERROR")) lastStop = line.take(240)
        }
    }

    fun profileArgs(): List<String> = installer.profile.args

    /** Starts the machine once per process. */
    @Synchronized
    fun boot(mode: BootMode) {
        if (thread != null) return
        _state.value = EmuState.Starting(mode)
        thread = Thread(null, { run(mode) }, "manta-guest", 64L shl 20).apply { start() }
    }

    fun key(function: String) { keys.add(function) }

    /**
     * Sends [steps] on the guest thread, each one the given number of guest dispatches after the previous one (the first after the script
     * starts), so the timing is the same on a fast phone, a slow phone, a throttled one or a paused one. [done] runs on the guest thread after
     * the last key (or at once if the machine is not running). Scripts run one after another.
     */
    fun keyScript(steps: List<Pair<Double, String>>, done: () -> Unit = {}) {
        if (thread == null || _state.value !is EmuState.Running) { done(); return }
        scripts.add(Script(steps, done))
    }

    /** Delivers due script keys; returns how many dispatches until the next one (or [Double.POSITIVE_INFINITY]). */
    private fun pumpScript(): Double {
        while (true) {
            val sc = running ?: (scripts.poll() ?: return Double.POSITIVE_INFINITY).also {
                running = it; runningIndex = 0; runningDue = MantaNative.nativeDispatches() + (it.steps.firstOrNull()?.first ?: 0.0)
            }
            if (runningIndex >= sc.steps.size) { running = null; runCatching { sc.done() }; continue }
            val left = runningDue - MantaNative.nativeDispatches()
            if (left > 0) return left
            MantaNative.nativeKey(sc.steps[runningIndex].second)
            runningIndex++
            if (runningIndex < sc.steps.size) runningDue = MantaNative.nativeDispatches() + sc.steps[runningIndex].first
        }
    }

    fun setPaused(p: Boolean) {
        paused = p
        _state.update { if (it is EmuState.Running) it.copy(paused = p) else it }
    }

    fun setSurface(surface: Surface?) = MantaNative.nativeSetSurface(surface)

    /** Current frame as a Bitmap (screenshots), or null before the first frame. */
    fun snapshot(): Bitmap? {
        val w = MantaNative.nativeFrameWidth()
        val h = MantaNative.nativeFrameHeight()
        if (w <= 0 || h <= 0) return null
        val b = Bitmap.createBitmap(w, h, Bitmap.Config.ARGB_8888)
        return if (MantaNative.nativeCopyFrame(b)) b else null
    }

    /** Saves the flash the firmware wrote (settings, channel lists, USB updates) for the next cold boot, then power-cycles via a new process. */
    fun powerCycle(context: Context, next: BootMode?) {
        if (thread != null) {
            paused = true
            Thread.sleep(60)
            runCatching { MantaNative.nativeSaveFlash(nvramFile(context).absolutePath) }
        }
        ProcessRestart.restart(context, next)
    }

    private fun run(mode: BootMode) {
        currentMode = mode
        Process.setThreadPriority(Process.THREAD_PRIORITY_URGENT_DISPLAY)
        try {
            if (!installer.installed()) {
                installer.install { d, t -> _state.value = EmuState.Installing(d, t) }
            }
            _state.value = EmuState.Starting(mode)
            MantaNative.nativeAttachLog()
            val args = installer.profile.args.toMutableList()
            if (mode == BootMode.COLD) {
                val i = args.indexOf("--load-state")
                if (i >= 0) repeat(2) { args.removeAt(i) }
                args.remove("--load-state-allow-extra-options")
                args += "--native-cold-boot"
                val nv = nvramFile(appContext)
                if (nv.exists() && nv.length() > 0) { args += "--nvram"; args += nv.absolutePath }
            }
            val rc = MantaNative.nativeStart(root.absolutePath, args.toTypedArray())
            if (rc != 0) {
                _state.value = EmuState.Failed("the emulator refused to start (code $rc)" + if (lastStop.isNotEmpty()) ": $lastStop" else "")
                return
            }
            _state.value = EmuState.Running(mode, paused)
            loop()
        } catch (t: Throwable) {
            _state.value = EmuState.Failed(t.message ?: t.toString())
        }
    }

    private fun loop() {
        perf?.onGuestThread(MantaNative.nativeTid())
        val rate = MantaNative.nativeAudioRate().takeIf { it > 0 } ?: 48000
        val track = runCatching {
            AudioTrack.Builder()
                .setAudioAttributes(AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).setContentType(AudioAttributes.CONTENT_TYPE_MOVIE).build())
                .setAudioFormat(AudioFormat.Builder().setEncoding(AudioFormat.ENCODING_PCM_16BIT).setSampleRate(rate).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).build())
                .setBufferSizeInBytes(rate * 4 * 35 / 100)   // ~0.35 s ahead at most, like the browser worker
                .setTransferMode(AudioTrack.MODE_STREAM)
                .build().apply { play() }
        }.getOrNull()
        val pcm = ShortArray(9600 * 2)
        var frames = 0
        var anyFrame = false
        var lastSeq = 0.0
        var statT = SystemClock.elapsedRealtime()
        var statD = MantaNative.nativeDispatches()
        while (true) {
            if (paused) {
                track?.pause()
                while (paused) Thread.sleep(30)
                track?.play()
            }
            val t0 = SystemClock.elapsedRealtimeNanos()
            while (true) { val k = keys.poll() ?: break; MantaNative.nativeKey(k) }
            var r = 0
            while (r == 0 && SystemClock.elapsedRealtimeNanos() - t0 < 16_000_000L) {
                val next = pumpScript()
                r = MantaNative.nativeStep(minOf(500_000.0, maxOf(1.0, next)))
            }
            // sound: blocking writes pace the machine to the sound's real time while it plays (the firmware's DTV decode runs ahead otherwise)
            while (true) {
                val n = MantaNative.nativeAudioRead(pcm)
                if (n <= 0) break
                if (soundOn && track != null) track.write(pcm, 0, n * 2, AudioTrack.WRITE_BLOCKING)
                if (n < pcm.size / 2) break
            }
            val seq = MantaNative.nativePresent()
            if (seq != lastSeq && seq > 0) { lastSeq = seq; frames++; anyFrame = true }
            perf?.reportWork(SystemClock.elapsedRealtimeNanos() - t0)
            if (r != 0) {
                running?.let { runCatching { it.done() } }; running = null
                while (true) { val sc = scripts.poll() ?: break; runCatching { sc.done() } }
                track?.release()
                val why = lastStop.ifEmpty { "the emulated machine stopped" }
                if (why.contains("whole-chip reset")) {
                    // The TV restarts itself: POWER after standby (EXPLORATORY PM51 standby model) boots it the way the user last started it; the
                    // firmware's own reset after a USB update needs a cold boot so the new flash runs. The flash the firmware wrote is kept.
                    _state.value = EmuState.Stopped("the TV is restarting ($why)")
                    powerCycle(appContext, if (why.contains("PM51")) currentMode else BootMode.COLD)
                    return
                }
                _state.value = EmuState.Stopped(why)
                return
            }
            val now = SystemClock.elapsedRealtime()
            if (now - statT >= 500) {
                val d = MantaNative.nativeDispatches()
                val secs = (now - statT) / 1000.0
                val mips = (d - statD) / secs / 1e6
                _stats.value = EmuStats(mips = mips, fps = frames / secs, dispatches = d, realtime = mips / 19.0, pictureShown = anyFrame)
                statT = now; statD = d; frames = 0
            }
        }
    }
}
