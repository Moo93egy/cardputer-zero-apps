package zerolink.app

import android.content.Context
import androidx.core.content.edit
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import okhttp3.OkHttpClient
import okhttp3.Request
import zerolink.core.Catalogue
import zerolink.core.DebVersion
import zerolink.core.InstalledApp
import zerolink.core.StoreApp
import java.io.File
import java.io.IOException
import java.time.LocalDate
import java.time.temporal.ChronoUnit
import java.util.concurrent.TimeUnit
import kotlin.random.Random

/** The Cardputer Zero store's catalogue, and what the user saved and looked at. */
class Store(private val context: Context, private val scope: CoroutineScope) {
    val apps = MutableStateFlow<List<StoreApp>>(emptyList())
    val loading = MutableStateFlow(false)
    val error = MutableStateFlow<Throwable?>(null)

    private val prefs = context.getSharedPreferences("store", Context.MODE_PRIVATE)
    val saved = MutableStateFlow(list("saved"))
    val history = MutableStateFlow(list("history"))

    private var fetched = 0L
    private var job: Job? = null

    fun refresh(force: Boolean = false) {
        if ((job?.isActive == true && !force) || (!force && System.currentTimeMillis() - fetched < 15 * 60_000)) return
        val old = job
        job = scope.launch {
            old?.cancelAndJoin()
            loading.value = true
            try {
                if (apps.value.isEmpty()) apps.value = cached(context)
                // The phone may just be getting online, so a failure is not the end.
                for (pause in listOf(3_000L, 8_000L, 20_000L, 0L)) {
                    try {
                        apps.value = fetch(context)
                        fetched = System.currentTimeMillis()
                        error.value = null
                        break
                    } catch (e: IOException) {
                        error.value = e
                        if (pause > 0) delay(pause)
                    }
                }
            } finally {
                loading.value = false
            }
        }
    }

    fun find(pkg: String) = apps.value.find { it.pkg == pkg }

    fun toggleSaved(pkg: String) {
        saved.update { if (pkg in it) it - pkg else listOf(pkg) + it }
        keep("saved", saved.value)
    }

    fun looked(pkg: String) {
        history.update { (listOf(pkg) + (it - pkg)).take(60) }
        keep("history", history.value)
    }

    fun clearHistory() {
        history.value = emptyList()
        keep("history", emptyList())
    }

    private fun list(key: String) = prefs.getString(key, "").orEmpty().split('\n').filter { it.isNotEmpty() }
    private fun keep(key: String, l: List<String>) = prefs.edit { putString(key, l.joinToString("\n")) }

    companion object {
        private val http = OkHttpClient.Builder().callTimeout(60, TimeUnit.SECONDS).build()
        private fun file(context: Context) = File(context.filesDir, "registry.json")

        suspend fun cached(context: Context): List<StoreApp> = withContext(Dispatchers.IO) {
            try {
                Catalogue.parse(file(context).readText()).apps
            } catch (_: IOException) {
                emptyList()
            } catch (_: IllegalArgumentException) {
                emptyList()
            }
        }

        suspend fun fetch(context: Context): List<StoreApp> = withContext(Dispatchers.IO) {
            http.newCall(Request.Builder().url(Catalogue.URL).build()).execute().use { r ->
                if (!r.isSuccessful) throw IOException("The store answered ${r.code}.")
                val text = r.body.string()
                val list = try {
                    Catalogue.parse(text).apps
                } catch (e: IllegalArgumentException) {
                    throw IOException("The store's catalogue could not be read.", e)
                }
                file(context).writeText(text)
                list
            }
        }

        /** Six apps for the week that was [ago] weeks before this one. Everyone sees the same ones. */
        fun picks(apps: List<StoreApp>, ago: Int = 0): List<StoreApp> {
            val week = ChronoUnit.WEEKS.between(LocalDate.of(2026, 1, 5), LocalDate.now()) - ago
            val good = apps.filter { it.screenshots.size >= 2 && it.description.length >= 200 && !it.icon.isNullOrEmpty() }.sortedBy { it.pkg }
            return good.shuffled(Random(week)).distinctBy { it.author.github }.take(6)
        }

        fun updates(installed: List<InstalledApp>, apps: List<StoreApp>): List<StoreApp> {
            val have = installed.associate { it.pkg to it.version }
            return apps.filter { a -> have[a.pkg]?.let { DebVersion.compare(a.version, it) > 0 } == true }
        }
    }
}
