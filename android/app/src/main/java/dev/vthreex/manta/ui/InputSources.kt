package dev.vthreex.manta.ui

import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.DesktopWindows
import androidx.compose.material.icons.outlined.SettingsInputAntenna
import androidx.compose.material.icons.outlined.SettingsInputComponent
import androidx.compose.material.icons.outlined.SettingsInputComposite
import androidx.compose.material.icons.outlined.SettingsInputHdmi
import androidx.compose.material.icons.outlined.SettingsInputSvideo
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateMapOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.setValue
import androidx.compose.ui.graphics.vector.ImageVector
import dev.vthreex.manta.engine.EmulatorController
import kotlin.math.abs

/**
 * The firmware's own input sources, in the order of its Input Source list (SOURCE key, raw 0x41; docs/source-switching.md).
 * [directKey] is the remote's direct source key where one exists (configs/input/ir-keymap.tsv); the rest are reached through the list.
 */
enum class Source(val label: String, val kind: String, val listIndex: Int, val directKey: Int?, val icon: ImageVector) {
    DTV("DTV", "Digital antenna (DVB-T)", 0, null, Icons.Outlined.SettingsInputAntenna),
    ATV("ATV", "Analogue antenna (PAL)", 1, null, Icons.Outlined.SettingsInputAntenna),
    AV1("AV 1", "Composite video", 2, 0x4E, Icons.Outlined.SettingsInputComposite),
    AV2("AV 2", "Composite video", 3, null, Icons.Outlined.SettingsInputComposite),
    SVIDEO("S-Video", "Y/C video", 4, 0xF3, Icons.Outlined.SettingsInputSvideo),
    SCART("SCART", "SCART line input", 5, null, Icons.Outlined.SettingsInputComposite),
    YPBPR("YPbPr", "Component video", 6, 0xEF, Icons.Outlined.SettingsInputComponent),
    HDMI1("HDMI 1", "HDMI port 1", 7, 0xF7, Icons.Outlined.SettingsInputHdmi),
    HDMI2("HDMI 2", "HDMI port 2", 8, null, Icons.Outlined.SettingsInputHdmi),
    VGA("VGA", "PC analogue RGB", 9, 0xF5, Icons.Outlined.DesktopWindows);

    /** File names under the profile root (note: input-picture= is one shared picture in the emulator, so the last plugged source's picture wins) for this source's picture and sound (the runtime functions take paths relative to it). */
    val picturePath get() = "data/input-${name.lowercase()}.bmp"
    fun soundPath(ext: String) = "data/sound-${name.lowercase()}.$ext"

    companion object {
        val TV = listOf(ATV, DTV)
        val NORMAL = listOf(HDMI1, HDMI2, AV1, AV2, SVIDEO, SCART, YPBPR, VGA)
    }
}

/**
 * How one EXPLORATORY signal model is driven: runtime functions sent through [EmulatorController.key], like remote keys.
 * [modes] empty = the model has no mode choice. [plug] gets the chosen mode and the picture path (null = the model's built-in picture).
 */
class SignalWire(
    val modes: List<String>,
    val picture: Boolean,
    val plug: (mode: String, picture: String?) -> List<String>,
    val unplug: List<String>,
)

/** A host-side EXPLORATORY sound model for a source: [plug] gets the sound file path (relative to the profile root). */
class SoundWire(val plug: (file: String) -> List<String>, val unplug: List<String>)

val HDMI_MODES = listOf("1920x1080@60", "1920x1080@50", "1920x1080@30", "1920x1080@25", "1920x1080@24", "1920x1080i@60", "1920x1080i@50",
    "1280x720@60", "1280x720@50", "1360x768@60", "1024x768@60", "800x600@60", "720x576@50", "720x480@60", "640x480@60")

/**
 * Which inputs have a signal / sound model in the emulator. A source missing here is shown disabled ("not built yet"); its switch button
 * still works, because the firmware switches on its own and shows NO SIGNAL. Add an entry here when a model lands; nothing else needs to change.
 * ATV and DTV signals are driven by their own panels (station list, multiplex), so only their sound can appear in [sound].
 */
private fun lineWire(conn: String) = SignalWire(emptyList(), picture = true,
    plug = { _, pic -> listOf(if (pic != null) "line-signal=$conn=$pic" else "line-signal=$conn") },
    unplug = listOf("line-signal=$conn=off"))

object InputWiring {
    val signal: Map<Source, SignalWire> = mapOf(
        // docs/hdmi-input-model.md: generated timing on HDMI port 0 + optional picture (input-picture= empty = built-in landscape).
        Source.HDMI1 to SignalWire(HDMI_MODES, picture = true,
            plug = { mode, pic -> listOf("input-picture=" + (pic ?: ""), "hdmi-signal=$mode") },
            unplug = listOf("hdmi-signal=off")),
        // HDMI port 2 (branch claude/project-thread-cjhavp): port-prefixed signal and its own picture.
        Source.HDMI2 to SignalWire(HDMI_MODES, picture = true,
            plug = { mode, pic -> listOf("input-picture=2:" + (pic ?: ""), "hdmi-signal=2:$mode") },
            unplug = listOf("hdmi-signal=2:off")),
        // PR #9: CVBS / Y/C line inputs (PAL only, no mode). Several can be plugged; only the selected one shows.
        Source.AV1 to lineWire("av1"),
        Source.AV2 to lineWire("av2"),
        Source.SVIDEO to lineWire("svideo"),
        Source.SCART to lineWire("scart"),
        // PR #8: analog ADC path. Same mode list as HDMI. Each cable only shows while its own connector is selected.
        Source.YPBPR to SignalWire(HDMI_MODES, picture = true,
            plug = { mode, pic -> listOf("input-picture=" + (pic ?: ""), "ypbpr-signal=$mode") },
            unplug = listOf("ypbpr-signal=off")),
        Source.VGA to SignalWire(HDMI_MODES, picture = true,
            plug = { mode, pic -> listOf("input-picture=" + (pic ?: ""), "vga-signal=$mode") },
            unplug = listOf("vga-signal=off")),
    )
    // PR #10 (ATV + analog) and #11 (HDMI): host-side sound, needs --exploratory-source-sound in the profile args (prepare_assets.py adds it).
    // Plays only while the firmware selects that source, it has a signal and the firmware's own mute is off. FILE = WAV/MP3, or "tone".
    val sound: Map<Source, SoundWire> = listOf(Source.ATV, Source.AV1, Source.AV2, Source.SVIDEO, Source.SCART, Source.YPBPR, Source.VGA,
        Source.HDMI1, Source.HDMI2).associateWith { s ->
        val id = s.name.lowercase()
        SoundWire(plug = { f -> listOf("source-sound=$id=$f") }, unplug = listOf("source-sound=$id=off"))
    }
}

/**
 * Switches the TV to a source the way a person would: the direct key where the remote has one, otherwise a direct key to the nearest
 * list neighbour that has one (so the list opens with a known highlight), then SOURCE, UP/DOWN to the target and OK.
 * The waits are counted in guest dispatches on the emulator thread ([EmulatorController.keyScript]), not wall-clock: the firmware hides its
 * Input Source list about 100M dispatches after the last key, so wall-clock waits landed on the anchor on a fast phone (AV 2 -> AV 1) and
 * could race the switch on a slow one. Host check (android/tools/host_run.cpp, live state): every route below lands on its own row of the
 * firmware's list, with these waits and also with all keys in one slice.
 */
object SourceSwitcher {
    private const val SOURCE = 0x41; private const val UP = 0x0B; private const val DOWN = 0x0E; private const val OK = 0x0D
    /** Direct-key sources proven to complete their switch (docs/source-switching.md matrix). */
    private val ANCHORS = listOf(Source.AV1, Source.SVIDEO, Source.HDMI1)
    private const val M = 1_000_000.0
    private const val SETTLE = 20 * M      // anchor key -> SOURCE (the list already highlights the new source at once on the host)
    private const val LIST_OPEN = 15 * M   // SOURCE -> first arrow
    private const val STEP = 4 * M         // between arrows and before OK; the list hides itself ~100M dispatches after a key

    var busy by mutableStateOf<Source?>(null)
        private set

    private fun raw(k: Int) = "raw=0x%02x".format(k)

    fun switchTo(src: Source) {
        if (busy != null) return
        src.directKey?.let { EmulatorController.key(raw(it)); return }
        val anchor = ANCHORS.minBy { abs(it.listIndex - src.listIndex) }
        val steps = src.listIndex - anchor.listIndex
        val keys = mutableListOf(0.0 to raw(anchor.directKey!!), SETTLE to raw(SOURCE))
        repeat(abs(steps)) { i -> keys += (if (i == 0) LIST_OPEN else STEP) to raw(if (steps > 0) DOWN else UP) }
        keys += STEP to raw(OK)
        busy = src
        EmulatorController.keyScript(keys) { busy = null }
    }

    /** Human-readable route, shown under the button so the macro isn't magic. */
    fun route(src: Source): String = src.directKey?.let { "Direct source key (raw 0x%02X)".format(it) } ?: run {
        val anchor = ANCHORS.minBy { abs(it.listIndex - src.listIndex) }
        val steps = src.listIndex - anchor.listIndex
        "${anchor.label} key, then SOURCE › ${if (steps > 0) "DOWN" else "UP"} ×${abs(steps)} › OK"
    }
}

/** Per-source UI state that outlives the sheet (it is reopened often). */
object NormalInputState {
    val plugged = mutableStateMapOf<Source, Boolean>()
    val pictures = mutableStateMapOf<Source, String>()     // display name of the chosen picture
    val modes = mutableStateMapOf<Source, String>()
    val sounds = mutableStateMapOf<Source, Pair<String, String>>()   // display name to path
}
