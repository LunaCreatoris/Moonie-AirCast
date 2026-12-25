package fr.lunacreatoris.moonie.aircast.ui

import androidx.compose.runtime.Composable
import androidx.compose.ui.semantics.SemanticsActions
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.hasAnyAncestor
import androidx.compose.ui.test.hasTestTag
import androidx.compose.ui.test.onRoot
import fr.lunacreatoris.moonie.aircast.core.AccessMode
import fr.lunacreatoris.moonie.aircast.core.DeviceId
import fr.lunacreatoris.moonie.aircast.core.fake.FakeEngine
import fr.lunacreatoris.moonie.aircast.core.fake.FakeFixtures
import fr.lunacreatoris.moonie.aircast.core.ui.DiagnosticsUiState
import fr.lunacreatoris.moonie.aircast.core.ui.Reducers
import fr.lunacreatoris.moonie.aircast.core.ui.SettingId
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.ui.components.EditTags
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout.assertApart
import fr.lunacreatoris.moonie.aircast.ui.harness.LocaleLayout.assertNoBreakInsideWord
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.ControlsSamples
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.QuickMenuItem
import fr.lunacreatoris.moonie.aircast.ui.screens.controls.QuickMenuTags
import fr.lunacreatoris.moonie.aircast.ui.screens.info.DiagnosticsScreen
import fr.lunacreatoris.moonie.aircast.ui.screens.info.DiagnosticsTags
import fr.lunacreatoris.moonie.aircast.ui.screens.info.InfoFixtures
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.PairedDevicesScreen
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.PairedDevicesTags
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsFixtures
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsScreen
import fr.lunacreatoris.moonie.aircast.ui.screens.settings.SettingsTags
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.HomeScreen
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.HomeTags
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.StreamFixtures
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.UpdateQuestion
import fr.lunacreatoris.moonie.aircast.ui.screens.stream.UpdateQuestionTags
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Test
import org.junit.runner.RunWith
import org.robolectric.RobolectricTestRunner

/**
 * Layouts that longer translations used to break, checked in every language of config/locales.txt: a word split
 * across two lines, a hint drawn over the control it is about, a list cut at the bottom with no sign of more.
 */
@OptIn(ExperimentalTestApi::class)
@RunWith(RobolectricTestRunner::class)
class LongTranslationsTest {
    private val hasTextLayout = SemanticsMatcher.keyIsDefined(SemanticsActions.GetTextLayoutResult)

    /** The node tagged [tag] or one inside it. */
    private fun inside(tag: String) = hasTestTag(tag) or hasAnyAncestor(hasTestTag(tag))

    private fun settings(section: SettingsSection, focus: SettingId? = null, editing: Boolean = false): @Composable () -> Unit {
        val state = Reducers.settings(section, SettingsFixtures.defaults, SettingsFixtures.app, pairedCount = 3, address = FakeFixtures.ADDRESS)
        return { SettingsScreen(state, SettingsFixtures.NoCallbacks, initialFocus = focus, initialEditing = editing) }
    }

    @Test
    fun `the settings title never splits a word`() = LocaleLayout.check(settings(SettingsSection.Receiver)) { tag ->
        onNode(inside(SettingsTags.TITLE) and hasTextLayout, useUnmergedTree = true).assertNoBreakInsideWord(tag)
    }

    @Test
    fun `the edit hint never covers the quick menu's A V pill`() = LocaleLayout.check({
        ControlsSamples.Overlay(menu = ControlsSamples.menu(avOffsetMs = 80), open = true, focus = QuickMenuItem.AvSync, avEditing = true)
    }) { tag ->
        val hint = onNode(hasTestTag(EditTags.HINT), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        val pill = onNode(hasTestTag(QuickMenuTags.item(QuickMenuItem.AvSync)), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        assertApart(tag, "edit hint and A/V pill", hint, pill)
        val screen = onRoot().fetchSemanticsNode().boundsInRoot
        assertEquals("$tag: the edit hint leaves the screen", hint, hint.intersect(screen))
    }

    @Test
    fun `the Home sign of a newer version and Settings stay whole on the screen, apart`() = LocaleLayout.check({
        HomeScreen(StreamFixtures.home(AccessMode.PIN).copy(update = "10.20.30"), onSettings = {})
    }) { tag ->
        val screen = onRoot().fetchSemanticsNode().boundsInRoot
        val sign = onNode(hasTestTag(HomeTags.UPDATE), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        val settings = onNode(hasTestTag(HomeTags.SETTINGS), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        assertEquals("$tag: the sign leaves the screen", sign, sign.intersect(screen))
        assertEquals("$tag: Settings leaves the screen", settings, settings.intersect(screen))
        assertApart(tag, "update sign and Settings", sign, settings)
    }

    @Test
    fun `the update question's answers stay whole on the screen`() = LocaleLayout.check({
        UpdateQuestion(onAnswer = {}, onLater = {})
    }) { tag ->
        val screen = onRoot().fetchSemanticsNode().boundsInRoot
        for (button in listOf(UpdateQuestionTags.YES, UpdateQuestionTags.NO)) {
            val bounds = onNode(hasTestTag(button), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
            assertEquals("$tag: $button leaves the screen", bounds, bounds.intersect(screen))
        }
    }

    @Test
    fun `the edit hint never covers the settings row being edited`() = LocaleLayout.check(
        settings(SettingsSection.Playback, SettingId.AvSync, editing = true),
    ) { tag ->
        val hint = onNode(hasTestTag(EditTags.HINT), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        val row = onNode(hasTestTag(SettingsTags.row(SettingId.AvSync)), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        assertApart(tag, "edit hint and A/V row", hint, row)
    }

    private fun manyDevices(focus: Int?): @Composable () -> Unit {
        val state = Reducers.pairedDevices(
            FakeFixtures.manyPairedDevices(SettingsFixtures.nowEpochS, FakeEngine.DEFAULT_SEED),
            SettingsFixtures.defaults,
            SettingsFixtures.nowEpochS,
        )
        return { PairedDevicesScreen(state, {}, { _, _ -> }, {}, focusIndex = focus) }
    }

    private fun count(test: androidx.compose.ui.test.ComposeUiTest, tag: String): Int =
        test.onAllNodes(hasTestTag(tag), useUnmergedTree = true).fetchSemanticsNodes().size

    @Test
    fun `a device list longer than the screen says there is more below`() = LocaleLayout.check(manyDevices(null)) { tag ->
        assertEquals("$tag: no cue that more devices are below", 1, count(this, PairedDevicesTags.MORE_BELOW))
        assertEquals("$tag: a cue of devices above the first one", 0, count(this, PairedDevicesTags.MORE_ABOVE))
    }

    @Test
    fun `the last device scrolls fully into view`() = LocaleLayout.check(manyDevices(13)) { tag ->
        val list = onNode(hasTestTag(PairedDevicesTags.LIST), useUnmergedTree = true).fetchSemanticsNode().boundsInRoot
        val last = onNode(hasTestTag(PairedDevicesTags.block(DeviceId("device-0014"))), useUnmergedTree = true)
            .fetchSemanticsNode().boundsInRoot
        assertTrue("$tag: the last device is cut ($last in $list)", last.top >= list.top - 1f && last.bottom <= list.bottom + 1f)
        assertEquals("$tag: a cue of more below the last device", 0, count(this, PairedDevicesTags.MORE_BELOW))
        assertEquals("$tag: no cue that devices are above", 1, count(this, PairedDevicesTags.MORE_ABOVE))
    }

    private fun diagnostics(state: DiagnosticsUiState) = LocaleLayout.check({ DiagnosticsScreen(state, {}) }) { tag ->
        val texts = onAllNodes(inside(DiagnosticsTags.FACTS) and hasTextLayout, useUnmergedTree = true)
        val count = texts.fetchSemanticsNodes().size
        assertTrue("$tag: no fact found", count >= 10)
        for (index in 0 until count) texts[index].assertNoBreakInsideWord(tag)
    }

    @Test
    fun `no diagnostics fact splits a word`() = diagnostics(InfoFixtures.DIAGNOSTICS)

    @Test
    fun `no diagnostics fact splits a word, overlay missing`() = diagnostics(InfoFixtures.DIAGNOSTICS_OVERLAY_MISSING)
}
