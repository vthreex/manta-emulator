package dev.vthreex.manta.ui

import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.material3.MaterialTheme
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.test.*
import androidx.compose.ui.test.junit4.createComposeRule
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner
import org.robolectric.annotation.Config
import org.robolectric.annotation.GraphicsMode

/** Landscape phone: the TV screen's usual orientation, where the sheet has the least room. */
@RunWith(RobolectricTestRunner::class)
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@Config(sdk = [35], qualifiers = "w891dp-h411dp-land-xxhdpi")
class InputsSheetScrollTest {
    @get:Rule val rule = createComposeRule()
    private val screenH = 411f * 3

    private fun top(label: String): Float? = rule.onAllNodes(hasText(label), useUnmergedTree = true).fetchSemanticsNodes().firstOrNull()
        ?.boundsInRoot?.takeIf { it.height > 0f }?.top
    private fun dump(tag: String) = println("[$tag] " + Source.NORMAL.joinToString(" ") { "${it.label}=${top(it.label)?.toInt() ?: "-"}" })
    private fun swipeUp() {
        rule.onNodeWithText("Normal").performTouchInput { swipe(Offset(centerX, centerY + 500f), Offset(centerX, centerY + 100f), 80) }
        rule.waitForIdle()
    }

    private fun open() {
        NormalInputState.plugged.clear()
        rule.setContent { MaterialTheme { Box(Modifier.fillMaxSize()) { InputsSheet(onDismiss = {}) } } }
        rule.waitForIdle()
    }

    @Test fun firstSwipeScrollsTheList() {
        open(); dump("start")
        val before = top("HDMI 1")
        assertTrue("HDMI 1 card visible when the sheet opens, was $before", before != null && before < screenH)
        swipeUp(); dump("swipe")
        assertTrue("first swipe moves the list", top("HDMI 1").let { it == null || it < before!! - 200 })
        repeat(6) { swipeUp() }
        dump("bottom")
        rule.onNodeWithText("VGA").assertIsDisplayed()
    }

    @Test fun openingACardKeepsItInView() {
        open()
        repeat(2) { swipeUp() }
        dump("scrolled")
        val label = Source.NORMAL.first { top(it.label)?.let { t -> t > 500 && t < screenH - 200 } == true }.label
        rule.onNodeWithText(label).performClick()
        rule.mainClock.advanceTimeBy(2000); rule.waitForIdle()
        dump("opened $label")
        val t = top(label)
        assertTrue("$label header stays on screen after opening it, top=$t", t != null && t >= 300 && t < screenH)
    }
}
