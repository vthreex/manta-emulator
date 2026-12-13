package dev.vthreex.manta.ui

import android.view.HapticFeedbackConstants
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.background
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ExperimentalLayoutApi
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.offset
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.widthIn
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.outlined.ExitToApp
import androidx.compose.material.icons.automirrored.outlined.List
import androidx.compose.material.icons.automirrored.outlined.VolumeOff
import androidx.compose.material.icons.outlined.Add
import androidx.compose.material.icons.outlined.Info
import androidx.compose.material.icons.automirrored.outlined.Input
import androidx.compose.material.icons.outlined.KeyboardArrowDown
import androidx.compose.material.icons.automirrored.outlined.KeyboardArrowLeft
import androidx.compose.material.icons.automirrored.outlined.KeyboardArrowRight
import androidx.compose.material.icons.outlined.KeyboardArrowUp
import androidx.compose.material.icons.outlined.Menu
import androidx.compose.material.icons.outlined.PowerSettingsNew
import androidx.compose.material.icons.outlined.Remove
import androidx.compose.material3.Icon
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Shape
import androidx.compose.ui.graphics.vector.ImageVector
import androidx.compose.ui.platform.LocalView
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import dev.vthreex.manta.engine.KeyMap

/** What a key press needs: the function name sent to the emulator, and the evidence shown on long press. */
class RemoteScope(val keyMap: KeyMap, val haptics: Boolean, val showCandidates: Boolean, val onKey: (String) -> Unit, val onInfo: (KeyMap.Entry) -> Unit)

@OptIn(ExperimentalFoundationApi::class)
@Composable
private fun RemoteScope.Key(
    fn: String, modifier: Modifier = Modifier, shape: Shape = RoundedCornerShape(16.dp), size: Dp = 52.dp, width: Dp = size,
    container: Color = MaterialTheme.colorScheme.surfaceContainerHighest, content: Color = MaterialTheme.colorScheme.onSurface,
    label: String? = null, icon: ImageVector? = null,
) {
    val entry = keyMap.entries[fn]
    val view = LocalView.current
    if (entry == null || (entry.candidate && !showCandidates)) {
        // not in the evidence table: the firmware has no proven code for it, so the key is shown but cannot be pressed
        Box(modifier.size(width, size).clip(shape).background(container.copy(alpha = .35f)).alpha(.4f), contentAlignment = Alignment.Center) {
            if (icon != null) Icon(icon, label ?: fn, tint = content) else Text(label ?: fn, color = content, fontSize = 12.sp)
        }
        return
    }
    Box(
        modifier.size(width, size).clip(shape).background(container)
            .combinedClickable(
                onClick = { if (haptics) view.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP); onKey(fn) },
                onLongClick = { if (haptics) view.performHapticFeedback(HapticFeedbackConstants.LONG_PRESS); onInfo(entry) },
                onClickLabel = label ?: fn,
            ),
        contentAlignment = Alignment.Center,
    ) {
        if (icon != null) Icon(icon, label ?: fn, tint = content) else Text(label ?: fn, color = content, fontWeight = FontWeight.Medium, fontSize = 13.sp, textAlign = TextAlign.Center)
        if (entry.candidate) Box(Modifier.align(Alignment.TopEnd).padding(6.dp).size(6.dp).clip(CircleShape).background(MaterialTheme.colorScheme.tertiary))
    }
}

@OptIn(ExperimentalLayoutApi::class)
@Composable
fun Remote(scope: RemoteScope, modifier: Modifier = Modifier, compact: Boolean = false) = with(scope) {
    val cs = MaterialTheme.colorScheme
    Column(modifier.widthIn(max = 420.dp).fillMaxWidth(), horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(14.dp)) {
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly) {
            Key("POWER", shape = CircleShape, container = cs.errorContainer, content = cs.onErrorContainer, icon = Icons.Outlined.PowerSettingsNew, label = "Power")
            Key("SOURCE", shape = CircleShape, icon = Icons.AutoMirrored.Outlined.Input, label = "Source")
            Key("INFO", shape = CircleShape, icon = Icons.Outlined.Info, label = "Info")
            Key("MUTE", shape = CircleShape, icon = Icons.AutoMirrored.Outlined.VolumeOff, label = "Mute")
        }
        DPad(scope)
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly) {
            Key("MENU", width = 96.dp, size = 44.dp, shape = RoundedCornerShape(22.dp), icon = null, label = "MENU", container = cs.secondaryContainer, content = cs.onSecondaryContainer)
            Key("EXIT", width = 96.dp, size = 44.dp, shape = RoundedCornerShape(22.dp), label = "EXIT", container = cs.secondaryContainer, content = cs.onSecondaryContainer)
        }
        Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly, verticalAlignment = Alignment.CenterVertically) {
            Rocker(scope, "VOL", "VOL+", "VOL-")
            Column(horizontalAlignment = Alignment.CenterHorizontally, verticalArrangement = Arrangement.spacedBy(8.dp)) {
                Key("EPG", width = 72.dp, size = 40.dp, label = "EPG")
                Key("LIST", width = 72.dp, size = 40.dp, icon = Icons.AutoMirrored.Outlined.List, label = "List")
                Key("RECALL", width = 72.dp, size = 40.dp, label = "RECALL")
            }
            Rocker(scope, "CH", "CH+", "CH-")
        }
        ColorRow(scope)
        if (!compact) {
            Digits(scope)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(8.dp, Alignment.CenterHorizontally), verticalArrangement = Arrangement.spacedBy(8.dp), modifier = Modifier.fillMaxWidth()) {
                for ((fn, label) in listOf("TTX" to "TTX", "SUBTITLE" to "SUBT", "LANGUAGE" to "LANG", "FAV" to "FAV", "SLEEP" to "SLEEP", "WIDE" to "WIDE",
                    "SMART_S" to "S.MODE", "SMART_P" to "P.MODE", "3D" to "3D", "L/R" to "L/R", "MENU_OPEN" to "MENU▸")) {
                    Key(fn, width = 72.dp, size = 38.dp, shape = RoundedCornerShape(12.dp), label = label, container = cs.surfaceContainerHigh)
                }
            }
        }
    }
}

@Composable
private fun DPad(scope: RemoteScope) = with(scope) {
    val cs = MaterialTheme.colorScheme
    Box(Modifier.size(196.dp).clip(CircleShape).background(cs.surfaceContainerHigh), contentAlignment = Alignment.Center) {
        val arrow = Modifier
        Key("UP", arrow.align(Alignment.TopCenter).offset(y = 6.dp), shape = CircleShape, size = 56.dp, icon = Icons.Outlined.KeyboardArrowUp, label = "Up", container = Color.Transparent)
        Key("DOWN", arrow.align(Alignment.BottomCenter).offset(y = (-6).dp), shape = CircleShape, size = 56.dp, icon = Icons.Outlined.KeyboardArrowDown, label = "Down", container = Color.Transparent)
        Key("LEFT", arrow.align(Alignment.CenterStart).offset(x = 6.dp), shape = CircleShape, size = 56.dp, icon = Icons.AutoMirrored.Outlined.KeyboardArrowLeft, label = "Left", container = Color.Transparent)
        Key("RIGHT", arrow.align(Alignment.CenterEnd).offset(x = (-6).dp), shape = CircleShape, size = 56.dp, icon = Icons.AutoMirrored.Outlined.KeyboardArrowRight, label = "Right", container = Color.Transparent)
        Key("OK", shape = CircleShape, size = 76.dp, label = "OK", container = cs.primary, content = cs.onPrimary)
    }
}

@Composable
private fun Rocker(scope: RemoteScope, title: String, up: String, down: String) = with(scope) {
    Surface(shape = RoundedCornerShape(30.dp), color = MaterialTheme.colorScheme.surfaceContainerHigh) {
        Column(Modifier.width(60.dp).padding(vertical = 4.dp), horizontalAlignment = Alignment.CenterHorizontally) {
            Key(up, shape = CircleShape, icon = Icons.Outlined.Add, label = "$title up", container = Color.Transparent)
            Text(title, style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(vertical = 2.dp))
            Key(down, shape = CircleShape, icon = Icons.Outlined.Remove, label = "$title down", container = Color.Transparent)
        }
    }
}

@Composable
private fun ColorRow(scope: RemoteScope) = with(scope) {
    // the remote's coloured keys; only those with an entry in the key table can be pressed (REC = red, YELLOW_ALT = yellow, PLAY = blue)
    Row(Modifier.fillMaxWidth(), horizontalArrangement = Arrangement.SpaceEvenly) {
        Key("REC", width = 64.dp, size = 30.dp, shape = RoundedCornerShape(15.dp), container = Color(0xFFD93A3A), content = Color.White, label = "●")
        Key("GREEN", width = 64.dp, size = 30.dp, shape = RoundedCornerShape(15.dp), container = Color(0xFF2E9E4F), content = Color.White, label = " ")
        Key("YELLOW_ALT", width = 64.dp, size = 30.dp, shape = RoundedCornerShape(15.dp), container = Color(0xFFE5C21C), content = Color.Black, label = " ")
        Key("PLAY", width = 64.dp, size = 30.dp, shape = RoundedCornerShape(15.dp), container = Color(0xFF2F6BD8), content = Color.White, label = "▶")
    }
}

@Composable
private fun Digits(scope: RemoteScope) = with(scope) {
    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        for (row in listOf(listOf("1", "2", "3"), listOf("4", "5", "6"), listOf("7", "8", "9"))) {
            Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) { row.forEach { Key("DIGIT_$it", width = 72.dp, size = 44.dp, label = it) } }
        }
        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            Box(Modifier.size(72.dp, 44.dp))
            Key("DIGIT_0", width = 72.dp, size = 44.dp, label = "0")
            Box(Modifier.size(72.dp, 44.dp))
        }
    }
}

@Composable
fun KeyHint(modifier: Modifier = Modifier) {
    Row(modifier, verticalAlignment = Alignment.CenterVertically, horizontalArrangement = Arrangement.spacedBy(6.dp)) {
        Box(Modifier.size(6.dp).clip(CircleShape).background(MaterialTheme.colorScheme.tertiary))
        Text("candidate key: name inferred from what the firmware draws · long-press any key for its evidence", style = MaterialTheme.typography.labelSmall, color = MaterialTheme.colorScheme.onSurfaceVariant)
    }
    Box(Modifier.height(0.dp))
}

/**
 * The buttons on the side of the TV (Manta LCD4214 local keypad). They are not remote keys: the emulator holds the TV's keypad ADC channel in the
 * level the stock firmware's own keypad table gives for each one (src/input/front_panel.hpp; the ladder voltage is EXPLORATORY), so a press takes
 * a moment, like a finger on the button.
 */
private val SIDE_PANEL = listOf("PANEL_MENU" to "MENU", "PANEL_SOURCE" to "SRC", "PANEL_CH+" to "CH+", "PANEL_CH-" to "CH−", "PANEL_VOL+" to "VOL+", "PANEL_VOL-" to "VOL−")

@Composable
fun SidePanel(haptics: Boolean, onKey: (String) -> Unit, modifier: Modifier = Modifier) {
    val view = LocalView.current
    Column(modifier, horizontalAlignment = Alignment.CenterHorizontally) {
        Text("TV side buttons", style = MaterialTheme.typography.labelMedium, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Surface(Modifier.padding(top = 6.dp), shape = RoundedCornerShape(14.dp), color = MaterialTheme.colorScheme.surfaceContainerHigh) {
            Row(Modifier.padding(6.dp), horizontalArrangement = Arrangement.spacedBy(4.dp)) {
                SIDE_PANEL.forEach { (fn, label) ->
                    Box(
                        Modifier.size(width = 46.dp, height = 34.dp).clip(RoundedCornerShape(10.dp)).background(MaterialTheme.colorScheme.surfaceContainerHighest)
                            .combinedClickableCompat(label) { if (haptics) view.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP); onKey(fn) },
                        contentAlignment = Alignment.Center,
                    ) { Text(label, fontSize = 11.sp, fontWeight = FontWeight.Medium, color = MaterialTheme.colorScheme.onSurface) }
                }
            }
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
private fun Modifier.combinedClickableCompat(label: String, onClick: () -> Unit): Modifier = this.combinedClickable(onClickLabel = label, onClick = onClick)
