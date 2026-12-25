package fr.lunacreatoris.moonie.aircast.settings

import android.content.Context
import androidx.datastore.core.DataStore
import androidx.datastore.core.DataStoreFactory
import androidx.datastore.core.handlers.ReplaceFileCorruptionHandler
import fr.lunacreatoris.moonie.aircast.core.ReceiverSettings
import fr.lunacreatoris.moonie.aircast.core.SettingsRepository
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.flow.Flow
import java.io.File

/**
 * The app's [SettingsRepository]: the settings in one DataStore file under the app's private files folder.
 * Writes are atomic (DataStore writes a temporary file and renames it); a corrupt file is replaced with the
 * defaults instead of crashing the receiver.
 *
 * One instance per file per process: DataStore refuses two stores on the same file.
 */
class DataStoreSettingsRepository(private val store: DataStore<ReceiverSettings>) : SettingsRepository {
    override val settings: Flow<ReceiverSettings> = store.data

    override suspend fun update(transform: (ReceiverSettings) -> ReceiverSettings) {
        store.updateData { transform(it) }
    }

    override suspend fun reset() {
        store.updateData { ReceiverSettings() }
    }

    companion object {
        /** The settings file's name, inside the app's files folder. */
        const val FILE_NAME: String = "receiver-settings.txt"

        /** The repository stored at [file], its work run in [scope]. */
        fun create(file: File, scope: CoroutineScope): DataStoreSettingsRepository =
            DataStoreSettingsRepository(
                DataStoreFactory.create(
                    serializer = ReceiverSettingsSerializer,
                    corruptionHandler = ReplaceFileCorruptionHandler { ReceiverSettings() },
                    scope = scope,
                    produceFile = { file },
                ),
            )

        /** The app's repository: [FILE_NAME] in the app's private files folder. */
        fun create(context: Context, scope: CoroutineScope): DataStoreSettingsRepository =
            create(File(context.applicationContext.filesDir, FILE_NAME), scope)
    }
}
