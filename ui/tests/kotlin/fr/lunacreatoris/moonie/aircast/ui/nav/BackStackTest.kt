package fr.lunacreatoris.moonie.aircast.ui.nav

import fr.lunacreatoris.moonie.aircast.core.ui.SettingsSection
import org.junit.Assert.assertEquals
import org.junit.Assert.assertFalse
import org.junit.Assert.assertThrows
import org.junit.Assert.assertTrue
import org.junit.Test

class BackStackTest {
    @Test
    fun `starts on home and cannot go back`() {
        val stack = BackStack()
        assertEquals(Destination.Home, stack.current)
        assertFalse(stack.canGoBack)
        assertEquals(stack, stack.pop())
    }

    @Test
    fun `push, pop and home`() {
        val stack = BackStack().push(Destination.Settings()).push(Destination.Rename)
        assertEquals(Destination.Rename, stack.current)
        assertEquals(Destination.Settings(), stack.pop().current)
        assertEquals(stack, stack.push(Destination.Rename))
        assertEquals(BackStack(), stack.push(Destination.Home))
    }

    @Test
    fun `replace switches the settings section without growing the stack`() {
        val stack = BackStack().push(Destination.Settings()).replace(Destination.Settings(SettingsSection.About))
        assertEquals(listOf(Destination.Home, Destination.Settings(SettingsSection.About)), stack.entries)
        assertEquals(BackStack().push(Destination.Credits), BackStack().replace(Destination.Credits))
        assertEquals(BackStack(), stack.replace(Destination.Home))
    }

    @Test
    fun `a stack always starts at home`() {
        assertThrows(IllegalArgumentException::class.java) { BackStack(emptyList()) }
        assertThrows(IllegalArgumentException::class.java) { BackStack(listOf(Destination.Rename)) }
    }

    @Test
    fun `navigator wraps the stack`() {
        val nav = Navigator()
        assertFalse(nav.back())
        nav.open(Destination.Settings())
        nav.replace(Destination.Settings(SettingsSection.System))
        nav.open(Destination.Diagnostics)
        assertEquals(Destination.Diagnostics, nav.current)
        assertTrue(nav.back())
        assertEquals(Destination.Settings(SettingsSection.System), nav.current)
        assertTrue(nav.back())
        assertEquals(Destination.Home, nav.current)
        assertFalse(nav.back())
    }
}
