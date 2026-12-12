package dev.vthreex.manta.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material3.Card
import androidx.compose.material3.CardDefaults
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import dev.vthreex.manta.BuildConfig

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun AboutScreen(onBack: () -> Unit) {
    Scaffold(topBar = { TopAppBar(title = { Text("About") }, navigationIcon = { IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, "Back") } }) }) { pad ->
        Column(Modifier.fillMaxSize().padding(pad).verticalScroll(rememberScrollState()).padding(16.dp).widthIn(max = 720.dp), verticalArrangement = Arrangement.spacedBy(12.dp)) {
            Text("Manta Emulator ${BuildConfig.VERSION_NAME}", style = MaterialTheme.typography.headlineSmall)
            Para("Boots the original, unmodified firmware of the Manta LCD4214 television (MStar MSD309). The firmware's MIPS code is statically recompiled to ARM64 " +
                "and runs on the emulator's model of the TV's chip: RIU peripherals, GE/GOP graphics, timers, interrupts, the co-processors and the SPI flash.")
            Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainer)) {
                Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text("Strict by default", style = MaterialTheme.typography.titleMedium)
                    Para("Unknown hardware stays unknown. Where the TV has hardware the emulator does not model (DVB-T demodulator, MPEG-2 decoder, analogue " +
                        "tuner, HDMI receiver, USB stick), opt-in models stand in for it. They are labelled EXPLORATORY in the log and in the Inputs panel. " +
                        "The profile is the same one the browser build uses (site/live/config.json).")
                    Para("Remote keys come from the evidence table configs/input/ir-keymap.tsv. Keys without a proven code are greyed out; candidate keys carry a dot.")
                }
            }
            Card(colors = CardDefaults.cardColors(containerColor = MaterialTheme.colorScheme.surfaceContainer)) {
                Column(Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text("Not emulated yet", style = MaterialTheme.typography.titleMedium)
                    Para("Sound outside DTV (audio DSP), AV/SCART/YPbPr/VGA signals, waking from standby, JPEG/video playback from USB, the USB stick in this app.")
                }
            }
            Para("The firmware image is copyright its owners and is included for interoperability and preservation (see firmware/README.md in the repository). " +
                "Third-party code: libmpeg2 (GPL-2.0), minimp3 (CC0), emu8051, Unicorn headers (GPL-2.0).")
        }
    }
}

@Composable
private fun Para(t: String) = Text(t, style = MaterialTheme.typography.bodyMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
