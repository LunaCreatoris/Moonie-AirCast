package fr.lunacreatoris.moonie.aircast.ui

import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.remember
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.text.style.TextAlign
import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import fr.lunacreatoris.moonie.aircast.ui.components.AircastButton
import fr.lunacreatoris.moonie.aircast.ui.components.AppTrait
import fr.lunacreatoris.moonie.aircast.ui.components.BackLink
import fr.lunacreatoris.moonie.aircast.ui.components.Brand
import fr.lunacreatoris.moonie.aircast.ui.components.ButtonKind
import fr.lunacreatoris.moonie.aircast.ui.components.CountdownBar
import fr.lunacreatoris.moonie.aircast.ui.components.CycleRow
import fr.lunacreatoris.moonie.aircast.ui.components.FloatingPanel
import fr.lunacreatoris.moonie.aircast.ui.components.HeroTitle
import fr.lunacreatoris.moonie.aircast.ui.components.InfoRow
import fr.lunacreatoris.moonie.aircast.ui.components.LinkRow
import fr.lunacreatoris.moonie.aircast.ui.components.MenuButton
import fr.lunacreatoris.moonie.aircast.ui.components.OverlayCard
import fr.lunacreatoris.moonie.aircast.ui.components.PinDigits
import fr.lunacreatoris.moonie.aircast.ui.components.ScreenTitle
import fr.lunacreatoris.moonie.aircast.ui.components.SectionNav
import fr.lunacreatoris.moonie.aircast.ui.components.StateKind
import fr.lunacreatoris.moonie.aircast.ui.components.StateLabel
import fr.lunacreatoris.moonie.aircast.ui.components.StepperRow
import fr.lunacreatoris.moonie.aircast.ui.components.ToggleRow
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastColors
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastText
import fr.lunacreatoris.moonie.aircast.ui.theme.AircastType
import fr.lunacreatoris.moonie.aircast.ui.theme.FocusInks
import fr.lunacreatoris.moonie.aircast.ui.theme.focusFill
import fr.lunacreatoris.moonie.aircast.ui.theme.mpx

/** Fixed sample compositions of the shared components, for their goldens and the harness's own tests. */
object ComponentSamples {
    /** Every settings row shape, the first one focused, beside the section nav. */
    @Composable
    fun Rows() {
        val focus = remember { FocusRequester() }
        LaunchedEffect(Unit) { focus.requestFocus() }
        Row(Modifier.fillMaxSize().padding(horizontal = 64.mpx, vertical = 40.mpx), horizontalArrangement = Arrangement.spacedBy(48.mpx)) {
            Column(Modifier.width(280.mpx), verticalArrangement = Arrangement.spacedBy(6.mpx)) {
                BackLink(onClick = {})
                ScreenTitle("Settings", Modifier.padding(top = 12.mpx, bottom = 18.mpx))
                SectionNav(
                    sections = SettingsSection.entries,
                    selected = SettingsSection.Playback,
                    label = { it.name },
                    onSelect = {},
                )
            }
            Column(Modifier.weight(1f)) {
                LinkRow("Name in AirPlay", "Defaults to this TV's name", "Living Room", {}, Modifier.focusRequester(focus))
                CycleRow("Access", "A new device types the code shown on the TV", "PIN", {}, {})
                ToggleRow("Start on boot", "Start the receiver when the box turns on", on = true, onToggle = {})
                ToggleRow("New connection takes over", "A new device waits until the current one stops", on = false, onToggle = {})
                StepperRow("A/V sync", "Sound plays 20 ms after the picture", "+20 ms", {}, {})
                InfoRow("Version", "The build installed on this box", "0.1.0 \u00b7 arm64-v8a")
                LinkRow("Reset", "Erase every setting and every paired device", null, {}, danger = true)
            }
        }
    }

    /** The button kinds and menu buttons around an overlay's content. */
    @Composable
    fun Controls() {
        val focus = remember { FocusRequester() }
        LaunchedEffect(Unit) { focus.requestFocus() }
        Column(Modifier.fillMaxSize().padding(40.mpx), verticalArrangement = Arrangement.spacedBy(24.mpx)) {
            OverlayCard {
                AircastText("Allow MacBook Pro?", style = AircastType.Heading)
                AircastText(
                    "It wants to mirror to this TV. Allowed devices are remembered.",
                    style = AircastType.Body,
                    color = AircastColors.InkSoft,
                    textAlign = TextAlign.Center,
                )
                Row(horizontalArrangement = Arrangement.spacedBy(16.mpx)) {
                    AircastButton("Allow", {}, Modifier.focusRequester(focus), kind = ButtonKind.Primary)
                    AircastButton("Deny", {}, kind = ButtonKind.Danger)
                }
            }
            Row(horizontalArrangement = Arrangement.spacedBy(16.mpx)) {
                AircastButton("Settings", {})
                MenuButton("Nerd mode", {}, active = true)
                MenuButton("Mute", {})
            }
        }
    }

    /**
     * The charter's pieces: the brand, a state label, a hero title shrunk to fit and one too long even at its floor,
     * the PIN cells and countdown, and a floating panel with an active menu button and the focused one.
     */
    @Composable
    fun Charter() {
        val focus = remember { FocusRequester() }
        LaunchedEffect(Unit) { focus.requestFocus() }
        Column(Modifier.fillMaxSize().padding(horizontal = 64.mpx, vertical = 40.mpx), verticalArrangement = Arrangement.spacedBy(20.mpx)) {
            Row(horizontalArrangement = Arrangement.spacedBy(48.mpx)) {
                Brand("AirCast", null, 56.mpx)
                Brand("AirCast", "0.1.0", 40.mpx)
                StateLabel("Ready to receive", StateKind.Success)
                StateLabel("Failed", StateKind.Danger)
            }
            // The four states inside a chalk fill, as in a focused element.
            Row {
                Row(
                    Modifier.focusFill(true).padding(horizontal = 12.mpx, vertical = 6.mpx),
                    horizontalArrangement = Arrangement.spacedBy(16.mpx),
                ) {
                    FocusInks(true) {
                        for (kind in StateKind.entries) StateLabel(kind.name, kind)
                    }
                }
            }
            HeroTitle("Living Room", Modifier.fillMaxWidth())
            HeroTitle("The receiver in the big living room upstairs, by the window", Modifier.fillMaxWidth())
            Row(horizontalArrangement = Arrangement.spacedBy(48.mpx)) {
                Column(verticalArrangement = Arrangement.spacedBy(16.mpx)) {
                    PinDigits(listOf('4', '8', '1', '9'))
                    CountdownBar(0.87f, Modifier.width(464.mpx))
                }
                FloatingPanel {
                    Row {
                        MenuButton("Nerd mode", {}, active = true)
                        MenuButton("Mute", {}, Modifier.focusRequester(focus))
                    }
                }
                Column(Modifier.width(120.mpx)) { AppTrait() }
            }
        }
    }
}
