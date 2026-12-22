package zerolink.app

import android.Manifest
import android.annotation.SuppressLint
import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.os.Build
import android.os.IBinder
import androidx.core.app.NotificationCompat
import androidx.core.app.NotificationManagerCompat
import androidx.core.app.ServiceCompat
import androidx.core.content.ContextCompat
import androidx.core.content.edit
import androidx.work.Constraints
import androidx.work.CoroutineWorker
import androidx.work.ExistingPeriodicWorkPolicy
import androidx.work.NetworkType
import androidx.work.PeriodicWorkRequestBuilder
import androidx.work.WorkManager
import androidx.work.WorkerParameters
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.SupervisorJob
import kotlinx.coroutines.cancel
import kotlinx.coroutines.launch
import zerolink.core.InstalledApp
import java.io.IOException
import java.util.concurrent.TimeUnit

object Notifications {
    const val WORK = "work"
    const val DONE = "done"
    const val UPDATES = "updates"

    fun createChannels(c: Context) = c.getSystemService(NotificationManager::class.java).createNotificationChannels(
        listOf(
            NotificationChannel(WORK, c.getString(R.string.channel_work), NotificationManager.IMPORTANCE_LOW),
            NotificationChannel(DONE, c.getString(R.string.channel_done), NotificationManager.IMPORTANCE_DEFAULT),
            NotificationChannel(UPDATES, c.getString(R.string.channel_updates), NotificationManager.IMPORTANCE_LOW),
        ),
    )

    fun build(c: Context, channel: String, title: String, text: String?): NotificationCompat.Builder = NotificationCompat.Builder(c, channel)
        .setSmallIcon(R.drawable.ic_smartphone)
        .setColor(0xFF20E47C.toInt())
        .setContentTitle(title)
        .setContentText(text)
        .setAutoCancel(true)
        .setContentIntent(PendingIntent.getActivity(c, 0, Intent(c, MainActivity::class.java), PendingIntent.FLAG_IMMUTABLE))

    @SuppressLint("MissingPermission") // checked
    fun show(c: Context, id: Int, n: Notification) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.TIRAMISU || has(c, Manifest.permission.POST_NOTIFICATIONS)) {
            NotificationManagerCompat.from(c).notify(id, n)
        }
    }
}

/** Keeps the connection open while something is sent or installed, also when the app is left. */
class WorkService : Service() {
    private val scope = CoroutineScope(SupervisorJob() + Dispatchers.Main.immediate)
    private var started = false

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        show(app.link.tasks.value.filter { !it.done }.minByOrNull { it.waiting })
        if (!started) {
            started = true
            val reported = app.link.tasks.value.filter { it.done }.mapTo(mutableSetOf()) { it.id }
            scope.launch {
                app.link.tasks.collect { list ->
                    for (t in list) if (t.done && reported.add(t.id) && !app.link.visible.value) report(t)
                    val running = list.filter { !it.done }.minByOrNull { it.waiting }
                    if (running != null) {
                        show(running)
                    } else {
                        ServiceCompat.stopForeground(this@WorkService, ServiceCompat.STOP_FOREGROUND_REMOVE)
                        stopSelf()
                    }
                }
            }
        }
        return START_NOT_STICKY
    }

    private fun show(t: Task?) {
        val n = Notifications.build(this, Notifications.WORK, t?.title ?: getString(R.string.app_name), t?.let { taskText(this, it) })
            .setOngoing(true)
            .setOnlyAlertOnce(true)
            .setProgress(100, maxOf(t?.percent ?: 0, 0), (t?.percent ?: -1) < 0)
            .build()
        val type = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) ServiceInfo.FOREGROUND_SERVICE_TYPE_CONNECTED_DEVICE else 0
        ServiceCompat.startForeground(this, 1, n, type)
    }

    private fun report(t: Task) =
        Notifications.show(this, 100 + t.id, Notifications.build(this, Notifications.DONE, t.title, taskText(this, t)).build())

    override fun onDestroy() = scope.cancel()

    companion object {
        fun start(c: Context) = try {
            ContextCompat.startForegroundService(c, Intent(c, WorkService::class.java))
        } catch (_: IllegalStateException) { // the app is in the background: the task runs without the notification
        }
    }
}

fun taskText(c: Context, t: Task): String = when {
    t.error != null -> errorText(c, t.error)
    t.done -> c.getString(
        when (t.kind) {
            "remove" -> R.string.task_removed
            "send" -> R.string.task_sent
            else -> R.string.task_installed
        },
    )
    t.waiting && t.kind != "send" -> c.getString(R.string.task_waiting)
    t.kind == "remove" -> c.getString(R.string.task_removing)
    t.percent >= 0 -> c.getString(if (t.kind == "send") R.string.task_sending else R.string.task_downloading, t.percent)
    t.kind == "send" -> c.getString(R.string.task_sending, 0)
    else -> c.getString(R.string.task_installing)
}

/** Looks once a day for new versions of the apps that were on the device. */
object Updates {
    private fun prefs(c: Context) = c.getSharedPreferences("updates", Context.MODE_PRIVATE)

    fun remember(c: Context, apps: List<InstalledApp>) = prefs(c).edit {
        putStringSet("installed", apps.mapTo(mutableSetOf()) { "${it.pkg} ${it.version}" })
    }

    fun schedule(c: Context, on: Boolean) {
        val work = WorkManager.getInstance(c)
        if (!on) {
            work.cancelUniqueWork("updates")
            return
        }
        val request = PeriodicWorkRequestBuilder<Check>(1, TimeUnit.DAYS)
            .setConstraints(Constraints.Builder().setRequiredNetworkType(NetworkType.CONNECTED).build())
            .setInitialDelay(6, TimeUnit.HOURS)
            .build()
        work.enqueueUniquePeriodicWork("updates", ExistingPeriodicWorkPolicy.KEEP, request)
    }

    class Check(context: Context, params: WorkerParameters) : CoroutineWorker(context, params) {
        override suspend fun doWork(): Result {
            val c = applicationContext
            val installed = prefs(c).getStringSet("installed", null).orEmpty().map { InstalledApp(it.substringBefore(' '), it.substringAfter(' ')) }
            if (installed.isEmpty()) return Result.success()
            val new = try {
                Store.updates(installed, Store.fetch(c))
            } catch (_: IOException) {
                return Result.retry()
            }
            // Each version is announced once.
            val key = new.map { "${it.pkg} ${it.version}" }.toSet()
            if ((key - prefs(c).getStringSet("announced", null).orEmpty()).isNotEmpty()) {
                val title = c.resources.getQuantityString(R.plurals.updates_ready, new.size, new.size)
                Notifications.show(c, 2, Notifications.build(c, Notifications.UPDATES, title, new.joinToString { it.title }).build())
                prefs(c).edit { putStringSet("announced", key) }
            }
            return Result.success()
        }
    }
}
