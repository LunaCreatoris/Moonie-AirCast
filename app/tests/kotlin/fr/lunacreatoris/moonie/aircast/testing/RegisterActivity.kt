package fr.lunacreatoris.moonie.aircast.testing

import android.app.Activity
import android.content.ComponentName
import android.content.Intent
import android.content.IntentFilter
import androidx.test.core.app.ApplicationProvider
import org.junit.rules.ExternalResource
import org.robolectric.Shadows.shadowOf

/** Declares [activity] to Robolectric's package manager as a launcher activity, for a rule that starts it. */
class RegisterActivity(
    private val activity: Class<out Activity>,
) : ExternalResource() {
    override fun before() {
        val context = ApplicationProvider.getApplicationContext<android.app.Application>()
        val component = ComponentName(context.packageName, activity.name)
        val pm = shadowOf(context.packageManager)
        pm.addActivityIfNotPresent(component)
        pm.addIntentFilterForActivity(
            component,
            IntentFilter(Intent.ACTION_MAIN).apply { addCategory(Intent.CATEGORY_LAUNCHER) },
        )
    }
}
