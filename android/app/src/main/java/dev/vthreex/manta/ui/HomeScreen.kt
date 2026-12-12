package dev.vthreex.manta.ui

import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.Article
import androidx.compose.material.icons.outlined.Bolt
import androidx.compose.material.icons.outlined.Info
import androidx.compose.material.icons.outlined.PowerSettingsNew
import androidx.compose.material.icons.outlined.RestartAlt
import androidx.compose.material.icons.outlined.Settings
import androidx.compose.material.icons.outlined.Tv
import androidx.compose.material3.AssistChip
import androidx.compose.material3.Button
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LargeTopAppBar
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Brush
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.input.nestedscroll.nestedScroll
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import dev.vthreex.manta.engine.BootMode
import dev.vthreex.manta.engine.EmuState
import dev.vthreex.manta.engine.EmulatorController
import dev.vthreex.manta.perf.PerfManager

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun HomeScreen(state: EmuState, onBoot: (BootMode) -> Unit, onOpenTv: () -> Unit, onSettings: () -> Unit, onLog: () -> Unit, onAbout: () -> Unit) {
    val scroll = TopAppBarDefaults.exitUntilCollapsedScrollBehavior()
    val ctx = LocalContext.current
    Scaffold(
        modifier = Modifier.nestedScroll(scroll.nestedScrollConnection),
        topBar = {
            LargeTopAppBar(
                title = { Text("Manta Emulator") },
                actions = {
                    IconButton(onClick = onLog) { Icon(Icons.AutoMirrored.Outlined.Article, "Log") }
                    IconButton(onClick = onAbout) { Icon(Icons.Outlined.Info, "About") }
                    IconButton(onClick = onSettings) { Icon(Icons.Outlined.Settings, "Settings") }
                },
                scrollBehavior = scroll,
            )
        },
    ) { pad ->
        Column(
            Modifier.fillMaxSize().padding(pad).verticalScroll(rememberScrollState()).padding(horizontal = 16.dp),
            verticalArrangement = Arrangement.spacedBy(16.dp),
            horizontalAlignment = Alignment.CenterHorizontally,
        ) {
            Column(Modifier.widthIn(max = 720.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
                TvCard(state, onBoot, onOpenTv, onPowerOff = { EmulatorController.powerCycle(ctx, null) })
                Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainer)) {
                    Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(8.dp)) {
                        Text("How it runs", style = MaterialTheme.typography.titleMedium)
                        Text(
                            "The TV's original, unmodified MStar firmware, statically recompiled from MIPS to native ARM64 code and running on the emulator's " +
                                "machine model. Every menu you see is drawn by the firmware itself. Hardware the emulator does not know is never faked: the " +
                                "models that stand in for missing hardware (DTV demodulator, MPEG-2 decode, signals) are labelled EXPLORATORY in the log.",
                            style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant,
                        )
                        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                            AssistChip(onClick = onSettings, label = { Text("No root needed") }, leadingIcon = { Icon(Icons.Outlined.Bolt, null, Modifier.size(18.dp)) })
                            AssistChip(onClick = onLog, label = { Text("Open log") })
                        }
                        Text(PerfManager.describeCpus(), style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.outline)
                    }
                }
                Spacer(Modifier.height(24.dp))
            }
        }
    }
}

@Composable
private fun TvCard(state: EmuState, onBoot: (BootMode) -> Unit, onOpenTv: () -> Unit, onPowerOff: () -> Unit) {
    Card(shape = RoundedCornerShape(28.dp), colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.primaryContainer)) {
        Column(Modifier.padding(20.dp), verticalArrangement = Arrangement.spacedBy(14.dp)) {
            // a little "panel": the firmware's NO SIGNAL blue
            Box(
                Modifier.fillMaxWidth().aspectRatio(16f / 9f).clip(RoundedCornerShape(16.dp))
                    .background(Brush.verticalGradient(listOf(Color(0xFF0B4F7A), Color(0xFF062B45)))),
                contentAlignment = Alignment.Center,
            ) {
                Column(horizontalAlignment = Alignment.CenterHorizontally) {
                    Icon(Icons.Outlined.Tv, null, tint = Color.White.copy(alpha = .9f), modifier = Modifier.size(56.dp))
                    Text(
                        when (state) {
                            is EmuState.Running -> if (state.paused) "Paused" else "On"
                            is EmuState.Starting -> "Starting…"
                            is EmuState.Installing -> "Unpacking firmware…"
                            is EmuState.Stopped -> "Stopped"
                            is EmuState.Failed -> "Failed"
                            EmuState.Idle -> "Standby"
                        },
                        color = Color.White, style = MaterialTheme.typography.titleLarge, fontWeight = FontWeight.SemiBold,
                    )
                }
            }
            Text("Manta LCD4214", style = MaterialTheme.typography.headlineSmall, color = MaterialTheme.colorScheme.onPrimaryContainer)
            Text("MStar MSD309 · original firmware · recompiled native engine", style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = .8f))
            when (state) {
                EmuState.Idle -> {
                    Button(onClick = { onBoot(BootMode.QUICK) }, Modifier.fillMaxWidth().height(52.dp)) {
                        Icon(Icons.Outlined.PowerSettingsNew, null); Spacer(Modifier.size(8.dp)); Text("Turn on")
                    }
                    OutlinedButton(onClick = { onBoot(BootMode.COLD) }, Modifier.fillMaxWidth()) {
                        Icon(Icons.Outlined.RestartAlt, null); Spacer(Modifier.size(8.dp)); Text("Cold boot from reset vector")
                    }
                    Text(
                        "Turn on resumes the saved NO SIGNAL state in about a second. Cold boot runs the boot ROM and the whole firmware start-up (about a minute) " +
                            "and keeps the settings the firmware saved to its flash last time.",
                        style = MaterialTheme.typography.bodySmall, color = MaterialTheme.colorScheme.onPrimaryContainer.copy(alpha = .75f),
                    )
                }
                is EmuState.Installing -> {
                    LinearProgressIndicator(progress = { if (state.total > 0) state.done.toFloat() / state.total else 0f }, Modifier.fillMaxWidth())
                    Text("First start: unpacking ${state.total / 1_000_000} MB of firmware and save state", style = MaterialTheme.typography.bodySmall)
                }
                else -> {
                    Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        Button(onClick = onOpenTv, Modifier.weight(1f)) { Text("Open TV") }
                        FilledTonalButton(onClick = onPowerOff, Modifier.weight(1f)) { Text("Power off") }
                    }
                    if (state is EmuState.Failed) Text(state.message, color = MaterialTheme.colorScheme.error, style = MaterialTheme.typography.bodySmall)
                    if (state is EmuState.Stopped) Text(state.reason, style = MaterialTheme.typography.bodySmall)
                }
            }
        }
    }
}
