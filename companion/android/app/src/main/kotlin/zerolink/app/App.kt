package zerolink.app

import android.app.Application
import android.content.Context
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import androidx.lifecycle.ProcessLifecycleOwner
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob

class App : Application() {
    val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    lateinit var link: Link private set
    lateinit var store: Store private set
    lateinit var repos: Repos private set
    lateinit var settings: Settings private set

    override fun onCreate() {
        super.onCreate()
        settings = Settings(this)
        link = Link(this, scope)
        store = Store(this, scope)
        repos = Repos(this)
        Notifications.createChannels(this)
        Updates.schedule(this, settings.notifyUpdates.value)
        ProcessLifecycleOwner.get().lifecycle.addObserver(object : DefaultLifecycleObserver {
            override fun onStart(owner: LifecycleOwner) {
                link.visible.value = true
                store.refresh()
            }

            override fun onStop(owner: LifecycleOwner) {
                link.visible.value = false
            }
        })
    }
}

val Context.app get() = applicationContext as App
