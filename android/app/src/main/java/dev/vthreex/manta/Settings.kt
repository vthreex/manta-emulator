package dev.vthreex.manta

import android.content.Context
import androidx.datastore.preferences.core.Preferences
import androidx.datastore.preferences.core.booleanPreferencesKey
import androidx.datastore.preferences.core.edit
import androidx.datastore.preferences.core.stringPreferencesKey
import androidx.datastore.preferences.preferencesDataStore
import dev.vthreex.manta.perf.PerfMode
import kotlinx.coroutines.flow.Flow
import kotlinx.coroutines.flow.map

private val Context.store by preferencesDataStore("settings")

enum class ThemeMode { SYSTEM, LIGHT, DARK }
enum class ScaleMode { FIT, STRETCH }

data class AppSettings(
    val perfMode: PerfMode = PerfMode.STANDARD,
    val pinBigCores: Boolean = true,
    val perfHints: Boolean = true,
    val sustained: Boolean = false,
    val sound: Boolean = true,
    val haptics: Boolean = true,
    val showStats: Boolean = true,
    val keepScreenOn: Boolean = true,
    val dynamicColor: Boolean = true,
    val theme: ThemeMode = ThemeMode.SYSTEM,
    val scale: ScaleMode = ScaleMode.FIT,
    val showCandidateKeys: Boolean = true,
)

class SettingsRepo(private val context: Context) {
    private object K {
        val perf = stringPreferencesKey("perf_mode")
        val pin = booleanPreferencesKey("pin_big")
        val hints = booleanPreferencesKey("perf_hints")
        val sustained = booleanPreferencesKey("sustained")
        val sound = booleanPreferencesKey("sound")
        val haptics = booleanPreferencesKey("haptics")
        val stats = booleanPreferencesKey("stats")
        val screen = booleanPreferencesKey("keep_screen")
        val dyn = booleanPreferencesKey("dynamic_color")
        val theme = stringPreferencesKey("theme")
        val scale = stringPreferencesKey("scale")
        val cand = booleanPreferencesKey("candidate_keys")
    }

    val flow: Flow<AppSettings> = context.store.data.map { read(it) }

    suspend fun update(f: (AppSettings) -> AppSettings) {
        context.store.edit { p ->
            val cur = read(p)
            val n = f(cur)
            p[K.perf] = n.perfMode.name; p[K.pin] = n.pinBigCores; p[K.hints] = n.perfHints; p[K.sustained] = n.sustained
            p[K.sound] = n.sound; p[K.haptics] = n.haptics; p[K.stats] = n.showStats; p[K.screen] = n.keepScreenOn
            p[K.dyn] = n.dynamicColor; p[K.theme] = n.theme.name; p[K.scale] = n.scale.name; p[K.cand] = n.showCandidateKeys
        }
    }

    private fun read(p: Preferences): AppSettings {
        val d = AppSettings()
        return AppSettings(
            perfMode = p[K.perf]?.let { runCatching { PerfMode.valueOf(it) }.getOrNull() } ?: d.perfMode,
            pinBigCores = p[K.pin] ?: d.pinBigCores, perfHints = p[K.hints] ?: d.perfHints, sustained = p[K.sustained] ?: d.sustained,
            sound = p[K.sound] ?: d.sound, haptics = p[K.haptics] ?: d.haptics, showStats = p[K.stats] ?: d.showStats,
            keepScreenOn = p[K.screen] ?: d.keepScreenOn, dynamicColor = p[K.dyn] ?: d.dynamicColor,
            theme = p[K.theme]?.let { runCatching { ThemeMode.valueOf(it) }.getOrNull() } ?: d.theme,
            scale = p[K.scale]?.let { runCatching { ScaleMode.valueOf(it) }.getOrNull() } ?: d.scale,
            showCandidateKeys = p[K.cand] ?: d.showCandidateKeys,
        )
    }
}
