package dev.vthreex.manta.ui

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.os.Build
import android.widget.Toast
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.selection.selectable
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.outlined.ContentCopy
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.ListItem
import androidx.compose.material3.ListItemDefaults
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.RadioButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Switch
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import dev.vthreex.manta.AppSettings
import dev.vthreex.manta.ThemeMode
import dev.vthreex.manta.perf.PerfManager
import dev.vthreex.manta.perf.PerfMode
import dev.vthreex.manta.perf.Root
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun SettingsScreen(s: AppSettings, update: (AppSettings) -> Unit, onBack: () -> Unit) {
    Scaffold(topBar = { TopAppBar(title = { Text("Settings") }, navigationIcon = { IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, "Back") } }) }) { pad ->
        Column(Modifier.fillMaxSize().padding(pad).verticalScroll(rememberScrollState()), horizontalAlignment = Alignment.CenterHorizontally) {
            Column(Modifier.widthIn(max = 720.dp).fillMaxWidth()) {
                Section("Performance")
                PerfModes(s, update)
                Toggle("Pin to the fastest cores", "Runs the guest thread on the big CPU cluster (${PerfManager.maskToList(PerfManager.bigCoreMask()).ifEmpty { "unknown" }}). No root needed.", s.pinBigCores) { update(s.copy(pinBigCores = it)) }
                Toggle("Performance hints", "Tells Android the thread has a 16 ms frame budget so clocks ramp up early (Android 12+).", s.perfHints, enabled = Build.VERSION.SDK_INT >= 31) { update(s.copy(perfHints = it)) }
                Toggle("Sustained performance mode", "Steadier clocks over long sessions on devices that support it; peak speed can be lower.", s.sustained) { update(s.copy(sustained = it)) }
                Text("Performance options apply at the next power-on of the TV.", Modifier.padding(horizontal = 16.dp, vertical = 4.dp), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.outline)

                Section("TV")
                Toggle("Sound", "EXPLORATORY DTV audio: the MP2 sound of the channel the firmware tunes. Other sources have no sound (the audio DSP is not emulated).", s.sound) { update(s.copy(sound = it)) }
                Toggle("Show speed", "Guest instructions per second and frames per second over the picture.", s.showStats) { update(s.copy(showStats = it)) }
                Toggle("Keep screen on", null, s.keepScreenOn) { update(s.copy(keepScreenOn = it)) }

                Section("Remote")
                Toggle("Haptic feedback", null, s.haptics) { update(s.copy(haptics = it)) }
                Toggle("Candidate keys", "Keys whose code is real but whose name is inferred (marked with a dot). Off = shown greyed out.", s.showCandidateKeys) { update(s.copy(showCandidateKeys = it)) }

                Section("Look")
                Toggle("Dynamic colour", "Use your wallpaper's colours (Android 12+).", s.dynamicColor, enabled = Build.VERSION.SDK_INT >= 31) { update(s.copy(dynamicColor = it)) }
                SingleChoiceSegmentedButtonRow(Modifier.fillMaxWidth().padding(16.dp)) {
                    ThemeMode.entries.forEachIndexed { i, t ->
                        SegmentedButton(selected = s.theme == t, onClick = { update(s.copy(theme = t)) }, shape = SegmentedButtonDefaults.itemShape(i, ThemeMode.entries.size)) {
                            Text(t.name.lowercase().replaceFirstChar { it.uppercase() })
                        }
                    }
                }
            }
        }
    }
}

@Composable
private fun PerfModes(s: AppSettings, update: (AppSettings) -> Unit) {
    val ctx = LocalContext.current
    val scope = rememberCoroutineScope()
    var rootStatus by remember { mutableStateOf<String?>(null) }
    val modes = listOf(
        Triple(PerfMode.STANDARD, "Standard", "No root, no ADB. Core pinning and performance hints. Recommended."),
        Triple(PerfMode.ADB, "ADB boost", "Run a few commands once from a computer: fixed performance clocks and game mode. Survives until reboot."),
        Triple(PerfMode.ROOT, "Root boost", "Sets the CPU governor to performance and raises the guest thread's priority through su while the TV runs."),
    )
    modes.forEach { (m, title, desc) ->
        ListItem(
            headlineContent = { Text(title) }, supportingContent = { Text(desc) },
            leadingContent = { RadioButton(selected = s.perfMode == m, onClick = null) },
            modifier = Modifier.selectable(selected = s.perfMode == m, role = Role.RadioButton) { update(s.copy(perfMode = m)) },
            colors = ListItemDefaults.colors(containerColor = MaterialTheme.colorScheme.surface),
        )
    }
    Card(Modifier.padding(16.dp).fillMaxWidth(), colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainer)) {
        Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
            Text(
                "The speed comes from the recompiled firmware (native code instead of an interpreter). ADB and root only stop the phone from lowering " +
                    "its clocks; how much that helps depends on the phone and has not been measured yet. Watch the speed line on the TV screen to compare.",
                style = MaterialTheme.typography.bodySmall,
            )
            when (s.perfMode) {
                PerfMode.STANDARD -> {}
                PerfMode.ADB -> {
                    Text("With USB debugging on, run from a computer:", style = MaterialTheme.typography.labelLarge)
                    PerfManager.ADB_COMMANDS.forEach { (what, cmd) -> Command(ctx, what, cmd) }
                    Text("Undo:", style = MaterialTheme.typography.labelLarge)
                    PerfManager.ADB_REVERT.forEach { Command(ctx, null, it) }
                }
                PerfMode.ROOT -> {
                    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                        FilledTonalButton(onClick = { scope.launch { rootStatus = withContext(Dispatchers.IO) { if (Root.available()) "Root access granted" else "No root access (su missing or denied)" } } }) { Text("Check root") }
                        OutlinedButton(onClick = { scope.launch { rootStatus = withContext(Dispatchers.IO) { PerfManager.revertRoot().let { if (it.ok) "Reverted governor and clocks" else "Revert failed: ${it.output.take(120)}" } } } }) { Text("Revert tweaks") }
                    }
                    rootStatus?.let { Text(it, style = MaterialTheme.typography.bodySmall) }
                }
            }
        }
    }
}

@Composable
private fun Command(ctx: Context, what: String?, cmd: String) {
    Column {
        if (what != null) Text(what, style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Row(verticalAlignment = Alignment.CenterVertically) {
            Text(cmd, Modifier.weight(1f), fontFamily = FontFamily.Monospace, style = MaterialTheme.typography.bodySmall)
            IconButton(onClick = {
                (ctx.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager).setPrimaryClip(ClipData.newPlainText("adb", cmd))
                if (Build.VERSION.SDK_INT < 33) Toast.makeText(ctx, "Copied", Toast.LENGTH_SHORT).show()
            }) { Icon(Icons.Outlined.ContentCopy, "Copy") }
        }
    }
}

@Composable
private fun Section(title: String) {
    HorizontalDivider(Modifier.padding(top = 8.dp))
    Text(title, Modifier.padding(start = 16.dp, top = 16.dp, bottom = 4.dp), style = MaterialTheme.typography.titleSmall, color = MaterialTheme.colorScheme.primary)
}

@Composable
private fun Toggle(title: String, desc: String?, value: Boolean, enabled: Boolean = true, onChange: (Boolean) -> Unit) {
    ListItem(
        headlineContent = { Text(title) },
        supportingContent = desc?.let { { Text(it) } },
        trailingContent = { Switch(checked = value, onCheckedChange = null, enabled = enabled) },
        modifier = Modifier.selectable(selected = value, enabled = enabled, role = Role.Switch) { onChange(!value) },
    )
}
