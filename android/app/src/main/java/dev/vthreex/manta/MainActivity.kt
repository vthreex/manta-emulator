package dev.vthreex.manta

import android.os.Build
import android.os.Bundle
import android.view.KeyEvent
import android.view.WindowManager
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.activity.enableEdgeToEdge
import androidx.compose.runtime.DisposableEffect
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.remember
import androidx.lifecycle.lifecycleScope
import androidx.navigation.compose.NavHost
import androidx.navigation.compose.composable
import androidx.navigation.compose.rememberNavController
import dev.vthreex.manta.engine.BootMode
import dev.vthreex.manta.engine.EmuState
import dev.vthreex.manta.engine.EmulatorController
import dev.vthreex.manta.engine.KeyMap
import dev.vthreex.manta.perf.PerfManager
import dev.vthreex.manta.ui.AboutScreen
import dev.vthreex.manta.ui.HomeScreen
import dev.vthreex.manta.ui.LogScreen
import dev.vthreex.manta.ui.MantaTheme
import dev.vthreex.manta.ui.SettingsScreen
import dev.vthreex.manta.ui.TvScreen
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.launch

class MainActivity : ComponentActivity() {
    private lateinit var settingsRepo: SettingsRepo
    @Volatile private var onTvScreen = false
    private var autoboot: BootMode? = null

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        enableEdgeToEdge()
        EmulatorController.init(this)
        settingsRepo = SettingsRepo(this)
        autoboot = intent.getStringExtra(EXTRA_AUTOBOOT)?.let { runCatching { BootMode.valueOf(it) }.getOrNull() }
        val keyMap = KeyMap.load(this)

        setContent {
            val settings by settingsRepo.flow.collectAsState(initial = AppSettings())
            val state by EmulatorController.state.collectAsState()
            LaunchedEffect(settings.sound) { EmulatorController.soundOn = settings.sound }
            LaunchedEffect(settings.keepScreenOn, state) {
                val on = settings.keepScreenOn && state is EmuState.Running
                if (on) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON) else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
            }
            LaunchedEffect(settings.sustained) {
                if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) runCatching { window.setSustainedPerformanceMode(settings.sustained) }
            }
            MantaTheme(settings) {
                val nav = rememberNavController()
                val start = remember { if (autoboot != null) "tv" else "home" }
                NavHost(nav, startDestination = start) {
                    composable("home") {
                        HomeScreen(
                            state = state,
                            onBoot = { mode -> boot(mode); nav.navigate("tv") { launchSingleTop = true } },
                            onOpenTv = { nav.navigate("tv") { launchSingleTop = true } },
                            onSettings = { nav.navigate("settings") },
                            onLog = { nav.navigate("log") },
                            onAbout = { nav.navigate("about") },
                        )
                    }
                    composable("tv") {
                        DisposableEffect(Unit) { onTvScreen = true; onDispose { onTvScreen = false } }
                        LaunchedEffect(Unit) { autoboot?.let { boot(it); autoboot = null } }
                        TvScreen(
                            state = state, settings = settings, keyMap = keyMap,
                            onBack = { if (!nav.popBackStack("home", false)) nav.navigate("home") { popUpTo(0) } },
                            onSettings = { s -> lifecycleScope.launch { settingsRepo.update { s } } },
                            onLog = { nav.navigate("log") },
                        )
                    }
                    composable("settings") { SettingsScreen(settings, { s -> lifecycleScope.launch { settingsRepo.update { s } } }, onBack = { nav.popBackStack() }) }
                    composable("log") { LogScreen(onBack = { nav.popBackStack() }) }
                    composable("about") { AboutScreen(onBack = { nav.popBackStack() }) }
                }
            }
        }
    }

    private fun boot(mode: BootMode) {
        if (EmulatorController.state.value !is EmuState.Idle) return
        lifecycleScope.launch {
            val s = settingsRepo.flow.first()
            EmulatorController.perf = PerfManager(applicationContext, s.perfMode, s.pinBigCores, s.perfHints)
            EmulatorController.boot(mode)
        }
    }

    // Hardware keyboards, gamepads and TV-box remotes drive the emulated IR remote while the TV screen is shown.
    override fun dispatchKeyEvent(event: KeyEvent): Boolean {
        if (onTvScreen && EmulatorController.state.value is EmuState.Running) {
            val fn = hardwareKey(event)
            if (fn != null) {
                if (event.action == KeyEvent.ACTION_DOWN && event.repeatCount % 3 == 0) EmulatorController.key(fn)
                return true
            }
        }
        return super.dispatchKeyEvent(event)
    }

    private fun hardwareKey(e: KeyEvent): String? = when (e.keyCode) {
        KeyEvent.KEYCODE_DPAD_UP -> "UP"
        KeyEvent.KEYCODE_DPAD_DOWN -> "DOWN"
        KeyEvent.KEYCODE_DPAD_LEFT -> "LEFT"
        KeyEvent.KEYCODE_DPAD_RIGHT -> "RIGHT"
        KeyEvent.KEYCODE_DPAD_CENTER, KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER, KeyEvent.KEYCODE_BUTTON_A -> "OK"
        KeyEvent.KEYCODE_MENU, KeyEvent.KEYCODE_M, KeyEvent.KEYCODE_BUTTON_START -> "MENU"
        KeyEvent.KEYCODE_ESCAPE, KeyEvent.KEYCODE_DEL, KeyEvent.KEYCODE_BUTTON_B -> "EXIT"
        KeyEvent.KEYCODE_I, KeyEvent.KEYCODE_INFO, KeyEvent.KEYCODE_BUTTON_X -> "INFO"
        KeyEvent.KEYCODE_S, KeyEvent.KEYCODE_TV_INPUT, KeyEvent.KEYCODE_BUTTON_Y -> "SOURCE"
        KeyEvent.KEYCODE_CHANNEL_UP, KeyEvent.KEYCODE_PAGE_UP, KeyEvent.KEYCODE_BUTTON_R1 -> "CH+"
        KeyEvent.KEYCODE_CHANNEL_DOWN, KeyEvent.KEYCODE_PAGE_DOWN, KeyEvent.KEYCODE_BUTTON_L1 -> "CH-"
        KeyEvent.KEYCODE_EQUALS, KeyEvent.KEYCODE_PLUS, KeyEvent.KEYCODE_BUTTON_R2 -> "VOL+"
        KeyEvent.KEYCODE_MINUS, KeyEvent.KEYCODE_BUTTON_L2 -> "VOL-"
        KeyEvent.KEYCODE_MUTE, KeyEvent.KEYCODE_VOLUME_MUTE -> "MUTE"
        KeyEvent.KEYCODE_GUIDE, KeyEvent.KEYCODE_E -> "EPG"
        KeyEvent.KEYCODE_PROG_RED -> "REC"
        KeyEvent.KEYCODE_PROG_BLUE, KeyEvent.KEYCODE_MEDIA_PLAY -> "PLAY"
        KeyEvent.KEYCODE_PROG_YELLOW -> "YELLOW_ALT"
        KeyEvent.KEYCODE_LAST_CHANNEL, KeyEvent.KEYCODE_R -> "RECALL"
        KeyEvent.KEYCODE_TV_POWER, KeyEvent.KEYCODE_P -> "POWER"
        in KeyEvent.KEYCODE_0..KeyEvent.KEYCODE_9 -> "DIGIT_${e.keyCode - KeyEvent.KEYCODE_0}"
        in KeyEvent.KEYCODE_NUMPAD_0..KeyEvent.KEYCODE_NUMPAD_9 -> "DIGIT_${e.keyCode - KeyEvent.KEYCODE_NUMPAD_0}"
        else -> null
    }

    companion object { const val EXTRA_AUTOBOOT = "autoboot" }
}
