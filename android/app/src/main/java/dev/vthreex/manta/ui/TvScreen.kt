package dev.vthreex.manta.ui

import android.app.Activity
import android.content.ContentValues
import android.content.Context
import android.content.res.Configuration
import android.graphics.Bitmap
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import android.view.SurfaceHolder
import android.view.SurfaceView
import android.widget.Toast
import androidx.compose.animation.AnimatedVisibility
import androidx.compose.animation.slideInHorizontally
import androidx.compose.animation.slideOutHorizontally
import androidx.compose.foundation.background
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxHeight
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ArrowBack
import androidx.compose.material.icons.automirrored.outlined.Article
import androidx.compose.material.icons.automirrored.outlined.VolumeOff
import androidx.compose.material.icons.automirrored.outlined.VolumeUp
import androidx.compose.material.icons.outlined.AspectRatio
import androidx.compose.material.icons.outlined.Cable
import androidx.compose.material.icons.outlined.Close
import androidx.compose.material.icons.outlined.MoreVert
import androidx.compose.material.icons.outlined.Pause
import androidx.compose.material.icons.outlined.PhotoCamera
import androidx.compose.material.icons.outlined.PlayArrow
import androidx.compose.material.icons.outlined.PowerSettingsNew
import androidx.compose.material.icons.outlined.RestartAlt
import androidx.compose.material.icons.outlined.SettingsRemote
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.FilledTonalButton
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.LinearProgressIndicator
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SmallFloatingActionButton
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalConfiguration
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.unit.dp
import androidx.compose.ui.viewinterop.AndroidView
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import dev.vthreex.manta.AppSettings
import dev.vthreex.manta.ScaleMode
import dev.vthreex.manta.engine.BootMode
import dev.vthreex.manta.engine.EmuState
import dev.vthreex.manta.engine.EmulatorController
import dev.vthreex.manta.engine.KeyMap
import java.io.File
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

private const val PANEL_ASPECT = 1360f / 768f

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun TvScreen(state: EmuState, settings: AppSettings, keyMap: KeyMap, onBack: () -> Unit, onSettings: (AppSettings) -> Unit, onLog: () -> Unit) {
    val ctx = LocalContext.current
    val landscape = LocalConfiguration.current.orientation == Configuration.ORIENTATION_LANDSCAPE
    var showInputs by remember { mutableStateOf(false) }
    var showRemote by remember { mutableStateOf(false) }
    var info by remember { mutableStateOf<KeyMap.Entry?>(null) }
    var menu by remember { mutableStateOf(false) }
    val paused = (state as? EmuState.Running)?.paused == true
    val scope = remember(keyMap, settings.haptics, settings.showCandidateKeys) {
        RemoteScope(keyMap, settings.haptics, settings.showCandidateKeys, onKey = { EmulatorController.key(it) }, onInfo = { info = it })
    }

    // landscape = immersive: hide the system bars while the TV fills the screen
    DisposableEffect(landscape) {
        val w = (ctx as? Activity)?.window
        val c = w?.let { WindowCompat.getInsetsController(it, it.decorView) }
        if (landscape) { c?.systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE; c?.hide(WindowInsetsCompat.Type.systemBars()) }
        onDispose { c?.show(WindowInsetsCompat.Type.systemBars()) }
    }

    val actions: @Composable () -> Unit = {
        IconButton(onClick = { EmulatorController.setPaused(!paused) }, enabled = state is EmuState.Running) {
            Icon(if (paused) Icons.Outlined.PlayArrow else Icons.Outlined.Pause, if (paused) "Resume" else "Pause")
        }
        IconButton(onClick = { onSettings(settings.copy(sound = !settings.sound)) }) {
            Icon(if (settings.sound) Icons.AutoMirrored.Outlined.VolumeUp else Icons.AutoMirrored.Outlined.VolumeOff, "Sound")
        }
        IconButton(onClick = { showInputs = true }, enabled = state is EmuState.Running) { Icon(Icons.Outlined.Cable, "Inputs") }
        IconButton(onClick = { menu = true }) { Icon(Icons.Outlined.MoreVert, "More") }
        DropdownMenu(expanded = menu, onDismissRequest = { menu = false }) {
            DropdownMenuItem(text = { Text("Screenshot") }, leadingIcon = { Icon(Icons.Outlined.PhotoCamera, null) }, onClick = { menu = false; screenshot(ctx) })
            DropdownMenuItem(
                text = { Text(if (settings.scale == ScaleMode.FIT) "Stretch to fill" else "Keep 16:9 panel shape") }, leadingIcon = { Icon(Icons.Outlined.AspectRatio, null) },
                onClick = { menu = false; onSettings(settings.copy(scale = if (settings.scale == ScaleMode.FIT) ScaleMode.STRETCH else ScaleMode.FIT)) },
            )
            DropdownMenuItem(text = { Text("Power cycle (resume state)") }, leadingIcon = { Icon(Icons.Outlined.PowerSettingsNew, null) }, onClick = { menu = false; EmulatorController.powerCycle(ctx, BootMode.QUICK) })
            DropdownMenuItem(text = { Text("Power cycle (cold boot)") }, leadingIcon = { Icon(Icons.Outlined.RestartAlt, null) }, onClick = { menu = false; EmulatorController.powerCycle(ctx, BootMode.COLD) })
            DropdownMenuItem(text = { Text("Log") }, leadingIcon = { Icon(Icons.AutoMirrored.Outlined.Article, null) }, onClick = { menu = false; onLog() })
        }
    }

    if (landscape) {
        Box(Modifier.fillMaxSize().background(Color.Black)) {
            Panel(state, settings, Modifier.fillMaxSize(), onLog)
            if (settings.showStats) Stats(Modifier.align(Alignment.TopStart).padding(12.dp))
            Row(Modifier.align(Alignment.TopEnd).padding(8.dp)) {
                Surface(shape = RoundedCornerShape(24.dp), color = Color.Black.copy(alpha = .45f), contentColor = Color.White) {
                    Row { IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, "Back") }; actions() }
                }
            }
            AnimatedVisibility(showRemote, Modifier.align(Alignment.CenterEnd).fillMaxHeight(), enter = slideInHorizontally { it }, exit = slideOutHorizontally { it }) {
                Surface(Modifier.width(340.dp).fillMaxHeight(), color = MaterialTheme.colorScheme.surfaceContainer.copy(alpha = .96f), shape = RoundedCornerShape(topStart = 28.dp, bottomStart = 28.dp)) {
                    Column(Modifier.verticalScroll(rememberScrollState()).padding(16.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.End) { IconButton(onClick = { showRemote = false }) { Icon(Icons.Outlined.Close, "Hide remote") } }
                        SidePanel(settings.haptics, { EmulatorController.key(it) }, Modifier.padding(bottom = 12.dp))
                        Remote(scope)
                        KeyHint(Modifier.padding(top = 12.dp))
                    }
                }
            }
            if (!showRemote) SmallFloatingActionButton(onClick = { showRemote = true }, Modifier.align(Alignment.BottomEnd).padding(16.dp)) { Icon(Icons.Outlined.SettingsRemote, "Remote") }
        }
    } else {
        Scaffold(
            topBar = {
                TopAppBar(
                    title = { Text("LCD4214") },
                    navigationIcon = { IconButton(onClick = onBack) { Icon(Icons.AutoMirrored.Outlined.ArrowBack, "Back") } },
                    actions = { actions() },
                    colors = TopAppBarDefaults.topAppBarColors(containerColor = MaterialTheme.colorScheme.surface),
                )
            },
        ) { pad ->
            Column(Modifier.fillMaxSize().padding(pad)) {
                Box(Modifier.fillMaxWidth().aspectRatio(PANEL_ASPECT).background(Color.Black)) {
                    Panel(state, settings, Modifier.fillMaxSize(), onLog)
                }
                if (settings.showStats) Stats(Modifier.padding(horizontal = 16.dp, vertical = 6.dp))
                Column(
                    Modifier.fillMaxWidth().weight(1f).verticalScroll(rememberScrollState()).padding(horizontal = 16.dp, vertical = 8.dp).navigationBarsPadding(),
                    horizontalAlignment = Alignment.CenterHorizontally,
                ) {
                    SidePanel(settings.haptics, { EmulatorController.key(it) }, Modifier.padding(bottom = 12.dp))
                    Remote(scope)
                    KeyHint(Modifier.padding(vertical = 12.dp))
                }
            }
        }
    }

    if (showInputs) InputsSheet(onDismiss = { showInputs = false })
    info?.let { e ->
        AlertDialog(
            onDismissRequest = { info = null },
            confirmButton = { TextButton(onClick = { info = null }) { Text("OK") } },
            title = { Text("${e.function} · raw 0x%02X".format(e.raw)) },
            text = {
                Column(Modifier.verticalScroll(rememberScrollState())) {
                    if (e.candidate) Text("Candidate: the code is real, the name is inferred.", color = MaterialTheme.colorScheme.tertiary, style = MaterialTheme.typography.labelLarge)
                    Text(e.evidence.ifEmpty { "No evidence note." }, style = MaterialTheme.typography.bodySmall, fontFamily = FontFamily.Monospace)
                }
            },
        )
    }
}

/** The emulated panel: a SurfaceView the native side draws into (the compositor scales 1360x768 to the view), plus start-up / error overlays. */
@Composable
private fun Panel(state: EmuState, settings: AppSettings, modifier: Modifier, onLog: () -> Unit) {
    val ctx = LocalContext.current
    Box(modifier, contentAlignment = Alignment.Center) {
        val surfaceMod = if (settings.scale == ScaleMode.FIT) Modifier.fillMaxSize().aspectRatio(PANEL_ASPECT) else Modifier.fillMaxSize()
        AndroidView(
            factory = { c ->
                SurfaceView(c).apply {
                    holder.addCallback(object : SurfaceHolder.Callback {
                        override fun surfaceCreated(h: SurfaceHolder) = EmulatorController.setSurface(h.surface)
                        override fun surfaceChanged(h: SurfaceHolder, f: Int, w: Int, hh: Int) = EmulatorController.setSurface(h.surface)
                        override fun surfaceDestroyed(h: SurfaceHolder) = EmulatorController.setSurface(null)
                    })
                }
            },
            modifier = surfaceMod,
        )
        when (state) {
            is EmuState.Installing -> Overlay {
                Text("Unpacking firmware and save state…", color = Color.White)
                LinearProgressIndicator(progress = { if (state.total > 0) state.done.toFloat() / state.total else 0f }, Modifier.width(220.dp).padding(top = 12.dp))
            }
            is EmuState.Starting, EmuState.Idle -> Overlay {
                CircularProgressIndicator(color = Color.White)
                Text(
                    if ((state as? EmuState.Starting)?.mode == BootMode.COLD) "Cold boot: the firmware is starting up (about a minute)" else "Starting the machine…",
                    color = Color.White, modifier = Modifier.padding(top = 12.dp),
                )
            }
            is EmuState.Running -> if (state.mode == BootMode.COLD) ColdBootHint()
            is EmuState.Stopped -> Overlay {
                Text("The emulated TV stopped", color = Color.White, style = MaterialTheme.typography.titleMedium)
                Text(state.reason, color = Color.White.copy(alpha = .8f), style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(8.dp))
                RestartButtons(ctx, onLog)
            }
            is EmuState.Failed -> Overlay {
                Text("Could not start", color = Color.White, style = MaterialTheme.typography.titleMedium)
                Text(state.message, color = Color.White.copy(alpha = .8f), style = MaterialTheme.typography.bodySmall, modifier = Modifier.padding(8.dp))
                RestartButtons(ctx, onLog)
            }
        }
    }
}

@Composable
private fun ColdBootHint() {
    val stats by EmulatorController.stats.collectAsState()
    // the panel stays black until the firmware turns the display on: say so instead of looking frozen
    if (!stats.pictureShown) Text(
        "Booting… %.1f G instructions".format(stats.dispatches / 1e9), color = Color.White.copy(alpha = .7f), style = MaterialTheme.typography.labelMedium,
        modifier = Modifier.padding(16.dp),
    )
}

@Composable
private fun RestartButtons(ctx: Context, onLog: () -> Unit) {
    Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
        Button(onClick = { EmulatorController.powerCycle(ctx, BootMode.COLD) }) { Text("Cold boot") }
        FilledTonalButton(onClick = { EmulatorController.powerCycle(ctx, BootMode.QUICK) }) { Text("Resume state") }
        TextButton(onClick = onLog) { Text("Log", color = Color.White) }
    }
}

@Composable
private fun Overlay(content: @Composable () -> Unit) {
    Box(Modifier.fillMaxSize().background(Color.Black.copy(alpha = .72f)), contentAlignment = Alignment.Center) {
        Column(horizontalAlignment = Alignment.CenterHorizontally, modifier = Modifier.padding(16.dp)) { content() }
    }
}

@Composable
private fun Stats(modifier: Modifier) {
    val s by EmulatorController.stats.collectAsState()
    Surface(modifier, shape = RoundedCornerShape(10.dp), color = Color.Black.copy(alpha = .55f), contentColor = Color.White) {
        Text(
            "%.1f M instr/s · %.0f fps · %.2f× DTV real time".format(s.mips, s.fps, s.realtime),
            style = MaterialTheme.typography.labelSmall, fontFamily = FontFamily.Monospace, modifier = Modifier.padding(horizontal = 8.dp, vertical = 4.dp),
        )
    }
}

private fun screenshot(ctx: Context) {
    val bmp = EmulatorController.snapshot() ?: run { Toast.makeText(ctx, "No picture yet", Toast.LENGTH_SHORT).show(); return }
    val name = "manta-" + SimpleDateFormat("yyyyMMdd-HHmmss", Locale.US).format(Date()) + ".png"
    val ok = runCatching {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            val v = ContentValues().apply {
                put(MediaStore.Images.Media.DISPLAY_NAME, name); put(MediaStore.Images.Media.MIME_TYPE, "image/png")
                put(MediaStore.Images.Media.RELATIVE_PATH, Environment.DIRECTORY_PICTURES + "/Manta")
            }
            val uri = ctx.contentResolver.insert(MediaStore.Images.Media.EXTERNAL_CONTENT_URI, v)!!
            ctx.contentResolver.openOutputStream(uri)!!.use { bmp.compress(Bitmap.CompressFormat.PNG, 100, it) }
            "Pictures/Manta/$name"
        } else {
            val f = File(ctx.getExternalFilesDir(Environment.DIRECTORY_PICTURES), name)
            f.outputStream().use { bmp.compress(Bitmap.CompressFormat.PNG, 100, it) }
            f.absolutePath
        }
    }
    Toast.makeText(ctx, ok.fold({ "Saved $it" }, { "Screenshot failed: ${it.message}" }), Toast.LENGTH_SHORT).show()
}
