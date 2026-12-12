package dev.vthreex.manta.ui

import android.content.Context
import android.graphics.Bitmap
import android.graphics.ImageDecoder
import android.net.Uri
import android.os.Build
import android.provider.MediaStore
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.PickVisualMediaRequest
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.outlined.Delete
import androidx.compose.material3.AssistChip
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.ExposedDropdownMenuBox
import androidx.compose.material3.ExposedDropdownMenuDefaults
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ExposedDropdownMenuAnchorType
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.PrimaryTabRow
import androidx.compose.material3.Slider
import androidx.compose.material3.Tab
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.unit.dp
import android.provider.OpenableColumns
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.size
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.ExpandLess
import androidx.compose.material.icons.outlined.ExpandMore
import androidx.compose.material.icons.outlined.Image
import androidx.compose.material.icons.outlined.Input
import androidx.compose.material.icons.outlined.MusicNote
import androidx.compose.material.icons.outlined.Tv
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.ListItem
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.ui.graphics.Color
import androidx.compose.foundation.relocation.BringIntoViewRequester
import androidx.compose.foundation.relocation.bringIntoViewRequester
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.LaunchedEffect
import kotlinx.coroutines.delay
import dev.vthreex.manta.engine.EmulatorController
import java.io.File
import java.io.FileOutputStream
import java.nio.ByteBuffer
import java.nio.ByteOrder

/**
 * EXPLORATORY signal inputs, the same messages the browser page sends (site/live/worker.js). Two tabs, like the source groups on the TV:
 * "TV" (ATV antenna stations, DTV multiplex) and "Normal" (the line inputs: HDMI, AV, S-Video, SCART, YPbPr, VGA). They model hardware
 * the emulator does not have; the firmware reacts to them with its own code. Which inputs have a model lives in [InputWiring].
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun InputsSheet(onDismiss: () -> Unit) {
    var tab by rememberSaveable { mutableStateOf(1) }
    // Opens fully: a half-open sheet put the open HDMI 1 card below the fold and made the first swipe move the sheet, not the list.
    ModalBottomSheet(onDismissRequest = onDismiss, sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = true)) {
        Column(Modifier.fillMaxWidth().padding(bottom = 24.dp)) {
            Text("Inputs", style = MaterialTheme.typography.titleLarge, modifier = Modifier.padding(start = 24.dp, bottom = 8.dp))
            PrimaryTabRow(selectedTabIndex = tab) {
                listOf("TV" to Icons.Outlined.Tv, "Normal" to Icons.Outlined.Input).forEachIndexed { i, (t, ic) ->
                    Tab(selected = tab == i, onClick = { tab = i }, text = { Text(t) }, icon = { Icon(ic, null) })
                }
            }
            Column(Modifier.verticalScroll(rememberScrollState()).padding(16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.tertiaryContainer)) {
                    Text(
                        "EXPLORATORY: signals from models of hardware the emulator does not have. The firmware's own code detects and shows them.",
                        Modifier.padding(12.dp), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onTertiaryContainer,
                    )
                }
                if (tab == 0) TvTab() else NormalTab()
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
private fun TvTab() {
    var which by rememberSaveable { mutableStateOf(0) }
    SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth()) {
        Source.TV.forEachIndexed { i, s ->
            SegmentedButton(selected = which == i, onClick = { which = i }, shape = SegmentedButtonDefaults.itemShape(i, Source.TV.size),
                icon = { SegmentedButtonDefaults.Icon(which == i) }) { Text(s.label) }
        }
    }
    val src = Source.TV[which]
    SwitchRow(src)
    if (src == Source.ATV) Antenna() else Dtv()
    if (src == Source.ATV) {
        HorizontalDivider()
        SoundRow(src)
    }
}

@Composable
private fun NormalTab() {
    // Cards open and close on their own. Opening one used to close the others, and the space freed above made the list jump
    // so the card just tapped slid out of view.
    var open by rememberSaveable { mutableStateOf(listOf(Source.HDMI1.name)) }
    Text("Plug a signal into any input, then switch the TV to it. Greyed-out inputs have no signal model yet: switching still works, " +
        "the TV just shows NO SIGNAL there.", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
    Source.NORMAL.forEach { s -> SourceCard(s, s.name in open) { open = if (s.name in open) open - s.name else open + s.name } }
}

@Composable
private fun SourceCard(src: Source, expanded: Boolean, onToggle: () -> Unit) {
    val wire = InputWiring.signal[src]
    val plugged = NormalInputState.plugged[src] == true
    val content = if (wire == null) MaterialTheme.colorScheme.onSurface.copy(alpha = 0.6f) else MaterialTheme.colorScheme.onSurface
    // A card opened by a tap scrolls into view once it has grown, so its controls aren't left below the edge of the sheet.
    val inView = remember { BringIntoViewRequester() }
    var tapped by remember { mutableStateOf(false) }
    LaunchedEffect(expanded, tapped) {
        if (expanded && tapped) { delay(450); inView.bringIntoView(); tapped = false }
    }
    Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh), modifier = Modifier.bringIntoViewRequester(inView)) {
        ListItem(
            headlineContent = { Text(src.label, color = content) },
            supportingContent = { Text(src.kind) },
            leadingContent = { Icon(src.icon, null, tint = if (plugged) MaterialTheme.colorScheme.primary else content) },
            trailingContent = {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                    StatusBadge(wire != null, plugged)
                    Icon(if (expanded) Icons.Outlined.ExpandLess else Icons.Outlined.ExpandMore, if (expanded) "Collapse" else "Expand")
                }
            },
            colors = ListItemDefaults.colors(containerColor = Color.Transparent),
            modifier = Modifier.clickable { tapped = !expanded; onToggle() },
        )
        AnimatedVisibility(expanded) {
            Column(Modifier.padding(start = 16.dp, end = 16.dp, bottom = 16.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
                SourceDetails(src, wire)
            }
        }
    }
}

@Composable
private fun StatusBadge(modelled: Boolean, plugged: Boolean) {
    val (text, bg, fg) = when {
        !modelled -> Triple("Not built yet", MaterialTheme.colorScheme.surfaceVariant, MaterialTheme.colorScheme.onSurfaceVariant)
        plugged -> Triple("Plugged in", MaterialTheme.colorScheme.primaryContainer, MaterialTheme.colorScheme.onPrimaryContainer)
        else -> Triple("Unplugged", MaterialTheme.colorScheme.secondaryContainer, MaterialTheme.colorScheme.onSecondaryContainer)
    }
    Surface(color = bg, contentColor = fg, shape = MaterialTheme.shapes.small) {
        Text(text, Modifier.padding(horizontal = 8.dp, vertical = 4.dp), style = MaterialTheme.typography.labelSmall)
    }
}

@OptIn(ExperimentalMaterial3Api::class, ExperimentalLayoutApi::class)
@Composable
private fun SourceDetails(src: Source, wire: SignalWire?) {
    val ctx = LocalContext.current
    val st = NormalInputState
    val plugged = st.plugged[src] == true
    val modes = wire?.modes.orEmpty()
    val mode = st.modes[src]?.takeIf { it in modes } ?: modes.firstOrNull() ?: ""
    var menu by remember { mutableStateOf(false) }
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.PickVisualMedia()) { uri ->
        if (uri != null) runCatching { writeBmp(ctx, uri, File(EmulatorController.root, src.picturePath)) }.onSuccess { st.pictures[src] = it }
    }
    val plug = { wire?.plug?.invoke(mode, if (st.pictures[src] != null) src.picturePath else null)?.forEach(EmulatorController::key) }

    if (wire == null) {
        Text("No signal model for ${src.label} yet. The controls unlock when it lands.", style = MaterialTheme.typography.bodySmall,
            color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    if (modes.isNotEmpty()) {
        ExposedDropdownMenuBox(expanded = menu, onExpandedChange = { menu = it }) {
            OutlinedTextField(mode, {}, readOnly = true, label = { Text("Mode") }, trailingIcon = { ExposedDropdownMenuDefaults.TrailingIcon(menu) },
                modifier = Modifier.menuAnchor(ExposedDropdownMenuAnchorType.PrimaryNotEditable).fillMaxWidth())
            ExposedDropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
                modes.forEach { m -> DropdownMenuItem(text = { Text(m) }, onClick = { st.modes[src] = m; menu = false }) }
            }
        }
    }
    if (wire == null || wire.picture) {
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
            OutlinedButton(onClick = { pick.launch(PickVisualMediaRequest(ActivityResultContracts.PickVisualMedia.ImageOnly)) }, enabled = wire != null) {
                Icon(Icons.Outlined.Image, null, Modifier.size(18.dp)); Spacer(Modifier.width(8.dp)); Text("Picture…")
            }
            val name = st.pictures[src]
            if (name != null) AssistChip(onClick = { st.pictures.remove(src) }, label = { Text(name) },
                trailingIcon = { Icon(Icons.Outlined.Close, "Use the built-in picture", Modifier.size(16.dp)) })
            else Text("Built-in picture", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
        }
    }
    SoundRow(src)
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Button(onClick = { plug(); st.sounds[src]?.let { (_, p) -> InputWiring.sound[src]?.plug?.invoke(p)?.forEach(EmulatorController::key) }; st.plugged[src] = true },
            enabled = wire != null) { Text(if (plugged) "Replug" else "Plug in") }
        OutlinedButton(onClick = {
            wire?.unplug?.forEach(EmulatorController::key); InputWiring.sound[src]?.unplug?.forEach(EmulatorController::key); st.plugged[src] = false
        }, enabled = wire != null && plugged) { Text("Unplug") }
    }
    SwitchRow(src)
}

/** "Switch to X" plus the route it takes (direct key, or the TV's own source list). */
@Composable
private fun SwitchRow(src: Source) {
    val busy = SourceSwitcher.busy
    Row(horizontalArrangement = Arrangement.spacedBy(12.dp), verticalAlignment = Alignment.CenterVertically) {
        FilledTonalButton(onClick = { SourceSwitcher.switchTo(src) }, enabled = busy == null) {
            Icon(Icons.Outlined.Input, null, Modifier.size(18.dp)); Spacer(Modifier.width(8.dp))
            Text(if (busy == src) "Switching…" else "Switch to ${src.label}")
        }
        Text(SourceSwitcher.route(src), style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant,
            modifier = Modifier.weight(1f))
    }
}

/** Sound file for a source. Disabled until that source has a sound model in [InputWiring.sound]. */
@Composable
private fun SoundRow(src: Source) {
    val ctx = LocalContext.current
    val wire = InputWiring.sound[src]
    val chosen = NormalInputState.sounds[src]
    var err by remember { mutableStateOf("") }
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) runCatching {
            val name = displayName(ctx, uri)
            val ext = name.substringAfterLast('.', "bin").lowercase().filter { it.isLetterOrDigit() }.take(5).ifEmpty { "bin" }
            val path = src.soundPath(ext)
            ctx.contentResolver.openInputStream(uri)!!.use { i -> FileOutputStream(File(EmulatorController.root, path).also { it.parentFile?.mkdirs() }).use { i.copyTo(it) } }
            NormalInputState.sounds[src] = name to path
            wire?.plug?.invoke(path)?.forEach(EmulatorController::key)
        }.onFailure { err = "Could not read the file: ${it.message}" }
    }
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
        OutlinedButton(onClick = { pick.launch(arrayOf("audio/*")) }, enabled = wire != null) {
            Icon(Icons.Outlined.MusicNote, null, Modifier.size(18.dp)); Spacer(Modifier.width(8.dp)); Text("Sound…")
        }
        when {
            wire == null -> Text("Sound: not built yet", style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
            chosen != null -> AssistChip(onClick = {
                NormalInputState.sounds.remove(src); wire.unplug.forEach(EmulatorController::key)
            }, label = { Text(chosen.first) }, trailingIcon = { Icon(Icons.Outlined.Close, "Remove the sound", Modifier.size(16.dp)) })
            else -> TextButton(onClick = {
                NormalInputState.sounds[src] = "1 kHz tone" to "tone"; wire.plug("tone").forEach(EmulatorController::key)
            }) { Text("Test tone") }
        }
    }
    if (err.isNotEmpty()) Text(err, style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.error)
}

private fun displayName(ctx: Context, uri: Uri): String =
    ctx.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME), null, null, null)?.use { c ->
        if (c.moveToFirst()) c.getString(0) else null
    } ?: uri.lastPathSegment ?: "sound"

private data class Station(val mhz: String, val level: Float, val title: String)
private object AntennaState { val stations = mutableStateListOf(Station("55.25", 1f, "")) }

@OptIn(ExperimentalLayoutApi::class)
@Composable
private fun Antenna() {
    val list = AntennaState.stations
    var info by remember { mutableStateOf("") }
    Text("Analogue PAL stations with the built-in picture. SOURCE › TV, then MENU › CHANNEL › Auto Tuning. Weak or off-frequency stations get snow.", style = MaterialTheme.typography.bodyMedium)
    list.forEachIndexed { i, s ->
        Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainerHigh)) {
            Column(Modifier.padding(12.dp)) {
                Row(verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                    OutlinedTextField(s.mhz, { list[i] = s.copy(mhz = it) }, label = { Text("MHz") }, singleLine = true, modifier = Modifier.width(110.dp),
                        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal))
                    OutlinedTextField(s.title, { v -> list[i] = s.copy(title = v.filter { it !in "|,~" }.take(20)) }, label = { Text("Name (optional)") }, singleLine = true, modifier = Modifier.weight(1f))
                    IconButton(onClick = { list.removeAt(i) }) { Icon(Icons.Outlined.Delete, "Remove") }
                }
                Text("Signal level %.0f%%".format(s.level * 100), style = MaterialTheme.typography.labelMedium)
                Slider(s.level, { list[i] = s.copy(level = it) })
            }
        }
    }
    FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        OutlinedButton(onClick = {
            val last = list.lastOrNull()?.mhz?.toDoubleOrNull() ?: 47.25
            list.add(Station("%.2f".format(java.util.Locale.US, last + 8), 1f, ""))
        }) { Text("Add station") }
        Button(onClick = {
            val parts = list.mapNotNull { s ->
                val mhz = s.mhz.replace(',', '.').toDoubleOrNull() ?: return@mapNotNull null
                "%s@%.2f".format(java.util.Locale.US, mhz.toString(), s.level) + if (s.title.isNotBlank()) "|${s.title}||0" else ""
            }
            EmulatorController.key("atv-stations=" + parts.joinToString(","))
            info = "Antenna connected: " + list.joinToString { it.mhz + " MHz" }
        }, enabled = list.isNotEmpty()) { Text("Connect antenna") }
    }
    if (info.isNotEmpty()) Text(info, style = MaterialTheme.typography.bodySmall)
}

@Composable
private fun Dtv() {
    val ctx = LocalContext.current
    var channel by rememberSaveable { mutableStateOf("47") }
    var own by rememberSaveable { mutableStateOf<String?>(null) }
    var info by remember { mutableStateOf("") }
    val pick = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) runCatching {
            val f = File(EmulatorController.root, "data/dtv-user.ts")
            ctx.contentResolver.openInputStream(uri)!!.use { i -> FileOutputStream(f).use { i.copyTo(it) } }
            own = uri.lastPathSegment ?: "your clip"
        }.onFailure { info = "Could not read the file: ${it.message}" }
    }
    Text(
        "DVB-T with channel names, programme guide, MPEG-2 video and MP2 sound. Already connected at start: the example multiplex (Emu News, Emu Movies) on UHF 47. " +
            "SOURCE › DTV, then MENU › CHANNEL › DTV Manual Tuning on that channel.",
        style = MaterialTheme.typography.bodyMedium,
    )
    OutlinedTextField(channel, { v -> channel = v.filter { it.isDigit() }.take(2) }, label = { Text("UHF channel (21–69)") }, singleLine = true,
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Number), modifier = Modifier.width(200.dp))
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp), verticalAlignment = Alignment.CenterVertically) {
        OutlinedButton(onClick = { pick.launch(arrayOf("video/mp2t", "video/*", "application/octet-stream", "*/*")) }) { Text("Own .ts clip…") }
        if (own != null) AssistChip(onClick = { own = null }, label = { Text(own!!) }, trailingIcon = { Icon(Icons.Outlined.Delete, "Use the example", Modifier.width(16.dp)) })
    }
    Text("An own clip must already be a DVB-T multiplex (MPEG-TS with PAT/PMT/SDT, MPEG-2 video, MP2 audio), e.g. made with tools/make_dtv_ts.py.",
        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    Button(onClick = {
        val ch = channel.toIntOrNull()?.takeIf { it in 21..69 } ?: run { info = "Channel must be 21–69"; return@Button }
        val mhz = 306 + 8 * ch
        EmulatorController.key("dtv-stations=$mhz|8|" + if (own != null) "data/dtv-user.ts" else "data/dtv.ts")
        info = "Broadcasting on UHF $ch ($mhz MHz)"
    }) { Text("Send broadcast") }
    if (info.isNotEmpty()) Text(info, style = MaterialTheme.typography.bodySmall)
}

/** Picture -> 32-bit top-down BMP (BGRA), the format the EXPLORATORY HDMI/ATV picture input reads. Large pictures are scaled to fit 1920x1080. */
private fun writeBmp(ctx: Context, uri: Uri, out: File): String {
    var bmp: Bitmap = if (Build.VERSION.SDK_INT >= 28) ImageDecoder.decodeBitmap(ImageDecoder.createSource(ctx.contentResolver, uri)) { d, _, _ ->
        d.allocator = ImageDecoder.ALLOCATOR_SOFTWARE
    } else @Suppress("DEPRECATION") MediaStore.Images.Media.getBitmap(ctx.contentResolver, uri)
    val s = minOf(1f, 1920f / bmp.width, 1080f / bmp.height)
    if (s < 1f) bmp = Bitmap.createScaledBitmap(bmp, (bmp.width * s).toInt().coerceAtLeast(1), (bmp.height * s).toInt().coerceAtLeast(1), true)
    if (bmp.config != Bitmap.Config.ARGB_8888) bmp = bmp.copy(Bitmap.Config.ARGB_8888, false)
    val w = bmp.width; val h = bmp.height
    val px = IntArray(w * h); bmp.getPixels(px, 0, w, 0, 0, w, h)
    val size = 54 + w * h * 4
    val b = ByteBuffer.allocate(size).order(ByteOrder.LITTLE_ENDIAN)
    b.put('B'.code.toByte()).put('M'.code.toByte()).putInt(size).putInt(0).putInt(54)
    b.putInt(40).putInt(w).putInt(-h).putShort(1).putShort(32).putInt(0).putInt(w * h * 4).putInt(2835).putInt(2835).putInt(0).putInt(0)
    for (p in px) b.putInt(p or (0xFF shl 24))   // ARGB int, little-endian = B G R A bytes
    out.parentFile?.mkdirs()
    out.writeBytes(b.array())
    return uri.lastPathSegment ?: "your picture"
}
