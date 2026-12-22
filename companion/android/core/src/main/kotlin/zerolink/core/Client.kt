package zerolink.core

import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.NonCancellable
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.channels.BufferOverflow
import kotlinx.coroutines.flow.MutableSharedFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeout
import kotlinx.serialization.Serializable
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonObjectBuilder
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.decodeFromJsonElement
import kotlinx.serialization.json.put
import java.io.Closeable
import java.io.IOException
import java.io.InputStream
import java.nio.ByteBuffer
import java.security.MessageDigest
import java.util.concurrent.ConcurrentHashMap
import java.util.concurrent.atomic.AtomicInteger

@Serializable
data class Status(
    val id: String = "", val name: String = "", val version: String = "", val model: String = "", val os: String = "",
    val uptime: Long = 0, val battery: Int = -1, val charging: Boolean = false, val temp: Double = 0.0,
    val memTotal: Long = 0, val memFree: Long = 0, val diskTotal: Long = 0, val diskFree: Long = 0,
    val ssid: String = "", val signal: Int = 0, val ip: String = "", val port: Int = 8637,
    val cpu: Int = -1, val swapTotal: Long = 0, val swapFree: Long = 0,
)

@Serializable data class Disk(val path: String = "", val total: Long = 0, val free: Long = 0)
@Serializable data class Process(val name: String = "", val memory: Long = 0)

@Serializable
data class Details(
    val kernel: String = "", val cores: Int = 0, val freq: Int = 0, val freqMax: Int = 0, val load: List<Double> = emptyList(),
    val processes: Int = 0, val packages: Int = 0, val apps: Int = 0, val volts: Double = 0.0, val received: Long = 0, val sent: Long = 0,
    val disks: List<Disk> = emptyList(), val top: List<Process> = emptyList(),
)

@Serializable
data class Network(val ssid: String, val signal: Int = 0, val security: String = "open", val saved: Boolean = false, val active: Boolean = false)

@Serializable
data class InstalledApp(val pkg: String, val version: String = "", val title: String = "", val removable: Boolean = false)

@Serializable
data class Job(
    val id: Int, val kind: String = "", val pkg: String = "", val title: String = "", val state: String = "",
    val percent: Int = 0, val error: String = "",
) {
    val finished get() = state == "done" || state == "failed"
}

@Serializable
data class PhoneInfo(val id: String, val name: String = "", val added: Long = 0, val self: Boolean = false)

@Serializable
data class Paired(val phone: String, val key: String, val device: String, val name: String)

@Serializable
private data class ErrorBody(val code: String = "failed", val msg: String = "")

@Serializable
private data class Incoming(val id: Int = 0, val r: JsonElement? = null, val e: ErrorBody? = null, val ev: String? = null, val p: JsonElement? = null)

@Serializable private data class Networks(val networks: List<Network>? = null)
@Serializable private data class Apps(val apps: List<InstalledApp>? = null)
@Serializable private data class Jobs(val jobs: List<Job>? = null)
@Serializable private data class OneJob(val job: Job)
@Serializable private data class Phones(val phones: List<PhoneInfo>? = null)
@Serializable private data class Album(val album: List<String>? = null)
@Serializable private data class Upload(val upload: Int)
@Serializable private data class Joined(val ssid: String = "", val ip: String = "")
@Serializable data class Uploaded(val path: String? = null, val job: Job? = null, val photo: String? = null)

/** An answer from the device that says no. [code] is one of PROTOCOL.md. */
class DeviceException(val code: String, message: String) : IOException(message) {
    val asksPassword get() = code == "need_password" || code == "wrong_password"
}

/** One open connection to a device. */
class Client(private val channel: Channel, scope: CoroutineScope) : Closeable {
    val kind get() = channel.kind
    val jobs = MutableSharedFlow<Job>(extraBufferCapacity = 64, onBufferOverflow = BufferOverflow.DROP_OLDEST)

    /** Completes when the connection ends. */
    val closed = CompletableDeferred<Unit>()

    private val next = AtomicInteger()
    private val waiting = ConcurrentHashMap<Int, CompletableDeferred<JsonElement>>()

    init {
        scope.launch(Dispatchers.IO) {
            var why: Throwable = IOException("The connection to the device ended.")
            try {
                while (true) {
                    val b = channel.receive()
                    if (b.isEmpty() || b[0].toInt() != 0) continue
                    val m = json.decodeFromString<Incoming>(b.decodeToString(1))
                    when {
                        m.ev == "job" && m.p != null -> jobs.tryEmit(json.decodeFromJsonElement(m.p))
                        m.e != null -> waiting.remove(m.id)?.completeExceptionally(DeviceException(m.e.code, m.e.msg))
                        else -> waiting.remove(m.id)?.complete(m.r ?: JsonObject(emptyMap()))
                    }
                }
            } catch (e: Exception) {
                if (e is IOException) why = IOException("The connection to the device ended.", e)
            }
            finish(why)
        }
    }

    private fun finish(why: Throwable) {
        closed.complete(Unit)
        channel.close()
        waiting.keys.toList().forEach { waiting.remove(it)?.completeExceptionally(why) }
    }

    override fun close() = finish(IOException("The connection was closed."))

    suspend fun call(method: String, timeoutMs: Long = 20_000, params: JsonObjectBuilder.() -> Unit = {}): JsonElement {
        val id = next.incrementAndGet()
        val answer = CompletableDeferred<JsonElement>()
        waiting[id] = answer
        try {
            val message = buildJsonObject {
                put("id", id)
                put("m", method)
                put("p", buildJsonObject(params))
            }.toString().encodeToByteArray()
            withContext(Dispatchers.IO) { channel.send(0, message) }
            if (closed.isCompleted) throw IOException("The connection to the device ended.")
            return withTimeout(timeoutMs) { answer.await() }
        } catch (e: TimeoutCancellationException) {
            throw IOException("The device did not answer in time.", e)
        } finally {
            waiting.remove(id)
        }
    }

    private suspend inline fun <reified T> ask(method: String, timeoutMs: Long = 20_000, noinline params: JsonObjectBuilder.() -> Unit = {}): T =
        json.decodeFromJsonElement(call(method, timeoutMs, params))

    suspend fun pair(phoneName: String): Paired = ask("pair") { put("name", phoneName) }
    suspend fun status(): Status = ask("status")
    suspend fun details(): Details = ask("details", 40_000)
    suspend fun scanWifi(): List<Network> = ask<Networks>("wifi.scan", 30_000).networks.orEmpty()

    suspend fun connectWifi(ssid: String, psk: String, hidden: Boolean = false, sudo: String? = null): String =
        ask<Joined>("wifi.connect", 110_000) { put("ssid", ssid); put("psk", psk); put("hidden", hidden); put("sudo", sudo.orEmpty()) }.ip

    suspend fun apps(): List<InstalledApp> = ask<Apps>("apps.list", 60_000).apps.orEmpty()
    suspend fun install(pkg: String, sudo: String? = null): Job =
        ask<OneJob>("apps.install", 60_000) { put("pkg", pkg); put("sudo", sudo.orEmpty()) }.job

    /** Lets the device download a .deb from [url] and install it. */
    suspend fun fetch(url: String, name: String, pkg: String, size: Long, sha256: String, sudo: String? = null): Job =
        ask<OneJob>("apps.fetch", 60_000) {
            put("url", url); put("name", name); put("pkg", pkg); put("size", size); put("sha256", sha256); put("sudo", sudo.orEmpty())
        }.job

    suspend fun remove(pkg: String, sudo: String? = null): Job =
        ask<OneJob>("apps.remove", 60_000) { put("pkg", pkg); put("sudo", sudo.orEmpty()) }.job

    suspend fun jobList(): List<Job> = ask<Jobs>("jobs").jobs.orEmpty()
    suspend fun album(): List<String> = ask<Album>("album.list").album.orEmpty()
    suspend fun removePhoto(id: String) { call("album.remove") { put("photo", id) } }
    suspend fun power(action: String, sudo: String? = null) { call("power") { put("action", action); put("sudo", sudo.orEmpty()) } }
    suspend fun phones(): List<PhoneInfo> = ask<Phones>("phones").phones.orEmpty()
    suspend fun removePhone(id: String) { call("phones.remove") { put("phone", id) } }

    /**
     * Sends a file. [askSudo] is called when a .deb needs the device's password: with false the first
     * time and true after a wrong one. It returns null to give up.
     */
    suspend fun upload(
        kind: String, name: String, size: Long, data: InputStream,
        askSudo: suspend (wrong: Boolean) -> String? = { null },
        progress: (Float) -> Unit = {},
    ): Uploaded {
        val id = ask<Upload>("upload.begin") { put("kind", kind); put("name", name); put("size", size) }.upload
        try {
            val sum = MessageDigest.getInstance("SHA-256")
            withContext(Dispatchers.IO) {
                val buffer = ByteArray(64 * 1024)
                val head = ByteBuffer.allocate(4).putInt(id).array()
                var done = 0L
                while (true) {
                    val n = data.read(buffer)
                    if (n < 0) break
                    if (closed.isCompleted) throw IOException("The connection to the device ended.")
                    sum.update(buffer, 0, n)
                    channel.send(1, head, buffer.copyOf(n))
                    done += n
                    if (size > 0) progress(done.toFloat() / size)
                }
            }
            val hash = sum.digest().joinToString("") { "%02x".format(it) }
            var sudo: String? = null
            while (true) {
                try {
                    return ask("upload.end", 90_000) { put("upload", id); put("sha256", hash); put("sudo", sudo.orEmpty()) }
                } catch (e: DeviceException) {
                    if (!e.asksPassword) throw e
                    sudo = askSudo(e.code == "wrong_password") ?: throw e
                }
            }
        } catch (e: Throwable) {
            // Also when the job was cancelled, which would stop a plain call.
            withContext(NonCancellable) {
                try {
                    if (!closed.isCompleted) call("upload.cancel", 3_000) { put("upload", id) }
                } catch (_: IOException) {
                }
            }
            throw e
        }
    }
}
