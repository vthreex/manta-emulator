package dev.vthreex.manta.ui

import android.content.Intent
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.itemsIndexed
import androidx.compose.foundation.lazy.rememberLazyListState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.outlined.Share
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilterChip
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.vthreex.manta.engine.EmulatorController

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun LogScreen(onBack: () -> Unit) {
    val log by EmulatorController.log.collectAsState()
    var labelledOnly by remember { mutableStateOf(false) }
    val ctx = LocalContext.current
    val shown = if (labelledOnly) log.filter { it.startsWith("EXPLORATORY") || it.startsWith("DIAGNOSTIC") || it.startsWith("CANDIDATE") } else log
    val list = rememberLazyListState()
    LaunchedEffect(shown.size) { if (shown.isNotEmpty()) list.scrollToItem(shown.size - 1) }
    Scaffold(topBar = {
        TopAppBar(
            title = { Text("Emulator log") },
            navigationIcon = { IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, "Back") } },
            actions = {
                FilterChip(selected = labelledOnly, onClick = { labelledOnly = !labelledOnly }, label = { Text("Labelled models") })
                IconButton(onClick = {
                    ctx.startActivity(Intent.createChooser(Intent(Intent.ACTION_SEND).setType("text/plain").putExtra(Intent.EXTRA_TEXT, log.joinToString("\n").takeLast(200_000)), "Share log"))
                }) { Icon(Icons.Outlined.Share, "Share") }
            },
        )
    }) { pad ->
        if (shown.isEmpty()) Text("Nothing yet. The log fills once the TV is on.", Modifier.padding(pad).padding(16.dp))
        LazyColumn(Modifier.fillMaxSize().padding(pad).padding(horizontal = 12.dp), state = list) {
            itemsIndexed(shown) { _, line ->
                val color = when {
                    line.startsWith("EXPLORATORY") -> MaterialTheme.colorScheme.tertiary
                    line.startsWith("ERROR") || line.contains("STOP") -> MaterialTheme.colorScheme.error
                    else -> MaterialTheme.colorScheme.onSurface
                }
                Text(line, fontFamily = FontFamily.Monospace, fontSize = 11.sp, lineHeight = 14.sp, color = color, modifier = Modifier.padding(vertical = 1.dp))
            }
        }
    }
}
