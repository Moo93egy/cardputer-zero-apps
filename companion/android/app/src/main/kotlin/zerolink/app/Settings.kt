package zerolink.app

import android.content.Context
import androidx.core.content.edit
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow

enum class Look { System, Dark, Light }

class Settings(private val context: Context) {
    private val prefs = context.getSharedPreferences("settings", Context.MODE_PRIVATE)
    private val _look = MutableStateFlow(Look.entries.find { it.name == prefs.getString("look", null) } ?: Look.Dark)
    private val _notifyUpdates = MutableStateFlow(prefs.getBoolean("notify", false))

    val look: StateFlow<Look> = _look
    val notifyUpdates: StateFlow<Boolean> = _notifyUpdates

    fun setLook(l: Look) {
        _look.value = l
        prefs.edit { putString("look", l.name) }
    }

    fun setNotifyUpdates(on: Boolean) {
        _notifyUpdates.value = on
        prefs.edit { putBoolean("notify", on) }
        Updates.schedule(context, on)
    }
}
