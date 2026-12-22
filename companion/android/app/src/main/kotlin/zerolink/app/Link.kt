package zerolink.app

import android.Manifest
import android.content.Context
import android.content.pm.PackageManager
import android.net.ConnectivityManager
import android.net.NetworkCapabilities
import android.net.Uri
import android.os.Build
import android.provider.OpenableColumns
import androidx.annotation.StringRes
import androidx.core.content.ContextCompat
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.CompletableDeferred
import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.CoroutineStart
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.delay
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.combine
import kotlinx.coroutines.flow.collectLatest
import kotlinx.coroutines.flow.distinctUntilChanged
import kotlinx.coroutines.flow.first
import kotlinx.coroutines.flow.map
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import kotlinx.coroutines.runInterruptible
import kotlinx.coroutines.sync.Mutex
import kotlinx.coroutines.sync.withLock
import kotlinx.coroutines.withContext
import kotlinx.coroutines.withTimeoutOrNull
import zerolink.core.B64
import zerolink.core.Channel
import zerolink.core.Client
import zerolink.core.DeviceException
import zerolink.core.InstalledApp
import zerolink.core.PairLink
import zerolink.core.Repo
import zerolink.core.RepoFile
import zerolink.core.Status
import zerolink.core.TcpTransport
import zerolink.core.Transport
import zerolink.core.UnknownKeyException
import java.io.IOException
import java.math.BigInteger
import java.net.InetAddress
import java.net.NetworkInterface
import java.net.Socket
import zerolink.core.Job as DeviceJob

/** A problem that is explained to the user in their language. */
class UserException(@param:StringRes val text: Int) : IOException()

sealed interface Conn {
    data object None : Conn
    data object Connecting : Conn
    data class Offline(val why: Throwable) : Conn
    data class Online(val kind: Transport.Kind) : Conn
}

/** One thing that is being sent or installed. [percent] is -1 when it is not known, [waiting] is true until its turn comes. */
data class Task(
    val id: Int, val title: String, val kind: String, val pkg: String = "", val percent: Int = -1, val waiting: Boolean = true,
    val done: Boolean = false, val error: Throwable? = null, val source: String = "",
)

/** The question for the device's own password. */
class PasswordAsk(val wrong: Boolean, val answer: CompletableDeferred<String?> = CompletableDeferred())

/** Everything the app knows about the paired device, and the connection to it. */
class Link(private val context: Context, private val scope: CoroutineScope) {
    private val vault = Vault(context)
    private val prefs = context.getSharedPreferences("link", Context.MODE_PRIVATE)

    val devices = MutableStateFlow(vault.load())
    val device = MutableStateFlow(devices.value.let { l -> l.find { it.id == prefs.getString("current", "") } ?: l.firstOrNull() })
    val conn = MutableStateFlow<Conn>(Conn.None)
    val status = MutableStateFlow<Status?>(null)
    val installed = MutableStateFlow<List<InstalledApp>?>(null)
    val tasks = MutableStateFlow<List<Task>>(emptyList())
    val password = MutableStateFlow<PasswordAsk?>(null)

    /** True while the app is on the screen. */
    val visible = MutableStateFlow(false)
    val busy = tasks.map { l -> l.any { !it.done } }.distinctUntilChanged()

    private val client = MutableStateFlow<Client?>(null)
    private val poke = MutableStateFlow(0)
    private var nextTask = 1

    init {
        scope.launch {
            combine(visible, busy, device.map { it?.id }.distinctUntilChanged(), poke) { v, b, id, p -> Triple(v || b, id, p) }
                .distinctUntilChanged()
                .collectLatest { (wanted, id) ->
                    if (id == null) conn.value = Conn.None
                    if (wanted && id != null) stayConnected(id)
                }
        }
    }

    /** Tries again now instead of at the next turn. */
    fun retry() = poke.update { it + 1 }

    private suspend fun stayConnected(id: String) {
        var pause = 2_000L
        while (true) {
            val d = devices.value.find { it.id == id } ?: return
            if (conn.value !is Conn.Offline) conn.value = Conn.Connecting
            try {
                connect(d).use { c ->
                    val events = scope.launch(start = CoroutineStart.UNDISPATCHED) { c.jobs.collect(::onJob) }
                    try {
                        status.value = c.status()
                        catchUp(c.jobList())
                        client.value = c
                        conn.value = Conn.Online(c.kind)
                        pause = 2_000L
                        session(d, c)
                    } finally {
                        events.cancel()
                    }
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                conn.value = Conn.Offline(e)
                if (e is UnknownKeyException) return
            } finally {
                client.value = null
            }
            delay(pause)
            pause = minOf(pause * 2, 20_000L)
        }
    }

    /** Runs until the connection ends, or until Wi-Fi can take over from Bluetooth. */
    private suspend fun session(d: Device, c: Client) {
        refreshApps(c)
        while (withTimeoutOrNull(8_000) { c.closed.await() } == null) {
            val s = c.status()
            status.value = s
            if (s.ip.isNotEmpty()) remember(d.id, s)
            if (c.kind == Transport.Kind.Bluetooth && s.ip.isNotEmpty() && reachable(s.ip, s.port)) return
        }
        throw IOException("The connection to the device ended.")
    }

    private fun remember(id: String, s: Status) = change { l -> l.map { if (it.id == id) it.copy(host = s.ip, port = s.port, name = s.name.ifBlank { it.name }) else it } }

    private fun change(f: (List<Device>) -> List<Device>) {
        val new = f(devices.value)
        if (new == devices.value) return
        devices.value = new
        vault.save(new)
        device.update { cur -> new.find { it.id == cur?.id } ?: new.firstOrNull() }
    }

    /** Sockets that use Wi-Fi even while the phone prefers mobile data. */
    @Suppress("DEPRECATION")
    private fun socket(host: String): Socket {
        val cm = context.getSystemService(ConnectivityManager::class.java)
        val to = if (Regex("[0-9.]+").matches(host)) InetAddress.getByName(host) else null
        fun near(a: InetAddress, bits: Int) = to != null && a.address.size == to.address.size &&
            BigInteger(1, a.address).shiftRight(32 - bits) == BigInteger(1, to.address).shiftRight(32 - bits)
        // The network that the device is on. It is none of Android's when the device uses the hotspot of this phone.
        cm.allNetworks.firstOrNull { n -> cm.getLinkProperties(n)?.linkAddresses.orEmpty().any { near(it.address, it.prefixLength) } }
            ?.let { return it.socketFactory.createSocket() }
        val own = try {
            NetworkInterface.getNetworkInterfaces()?.toList().orEmpty().flatMap { it.interfaceAddresses }
        } catch (_: IOException) {
            emptyList()
        }
        if (own.any { a -> a?.address != null && near(a.address, a.networkPrefixLength.toInt()) }) return Socket()
        val wifi = cm.allNetworks.firstOrNull { n ->
            cm.getNetworkCapabilities(n)?.let {
                it.hasTransport(NetworkCapabilities.TRANSPORT_WIFI) && !it.hasTransport(NetworkCapabilities.TRANSPORT_VPN)
            } == true
        }
        return wifi?.socketFactory?.createSocket() ?: Socket()
    }

    private suspend fun tcp(host: String, port: Int) = runInterruptible(Dispatchers.IO) { TcpTransport(host, port, 3_000, socket(host)) }

    private suspend fun reachable(host: String, port: Int) = try {
        tcp(host, port).close()
        true
    } catch (_: IOException) {
        false
    }

    private suspend fun connect(d: Device): Client {
        val key = vault.open(d.key) ?: throw UnknownKeyException()
        return open(d.host, d.port, d.id, d.phone, key)
    }

    /** Wi-Fi first because it is faster, then Bluetooth. */
    private suspend fun open(host: String, port: Int, device: String, id: String, key: ByteArray): Client {
        var wifi: IOException? = null
        if (host.isNotEmpty()) {
            try {
                return secure(tcp(host, port), id, key)
            } catch (e: UnknownKeyException) {
                throw e // also after another device got this address: pairing again is safe, trusting it is not
            } catch (e: IOException) {
                wifi = e
            }
        }
        if (!hasBluetoothPermission(context)) throw UserException(if (wifi != null) R.string.error_wifi_no_bluetooth_permission else R.string.error_bluetooth_permission)
        return secure(openBluetooth(context, device), id, key)
    }

    private suspend fun secure(t: Transport, id: String, key: ByteArray): Client = withContext(Dispatchers.IO) {
        val channel = try {
            Channel.open(t, id, key)
        } catch (e: Exception) {
            t.close()
            throw e
        }
        Client(channel, scope)
    }

    suspend fun pair(link: PairLink) {
        val name = Build.MODEL.let { if (it.startsWith(Build.MANUFACTURER, true)) it else "${Build.MANUFACTURER} $it" }
        val p = try {
            open(link.host, link.port, link.device, "pair", link.secret).use { c ->
                try {
                    c.pair(name)
                } catch (_: IOException) { // a code works once; after that the device hangs up
                    throw UserException(R.string.error_old_code)
                }
            }
        } catch (_: UnknownKeyException) {
            throw UserException(R.string.error_old_code)
        }
        if (p.device != link.device) throw UserException(R.string.error_wrong_device)
        val d = Device(p.device, p.name.ifBlank { link.name }, p.phone, vault.seal(p.key), link.host, link.port)
        val new = devices.value.filter { it.id != d.id } + d
        vault.save(new)
        devices.value = new
        select(d)
        retry()
    }

    fun select(d: Device) {
        if (device.value?.id != d.id) {
            status.value = null
            installed.value = null
            conn.value = Conn.Connecting
        }
        device.value = d
        prefs.edit().putString("current", d.id).apply()
    }

    /** Forgets [d], and asks it to forget this phone when it can be reached. */
    suspend fun forget(d: Device) {
        if (device.value?.id == d.id) {
            val c = client.value
            if (c != null) withTimeoutOrNull(4_000) { runCatching { c.removePhone(d.phone) } }
            status.value = null
            installed.value = null
        }
        change { l -> l.filter { it.id != d.id } }
        if (devices.value.isEmpty()) device.value = null
    }

    /** Runs [block] on the connection. Waits a moment for one that is just being made. */
    suspend fun <T> use(block: suspend (Client) -> T): T {
        if (device.value == null) throw UserException(R.string.error_no_device)
        val c = client.value ?: withTimeoutOrNull(15_000) { client.first { it != null } } ?: throw UserException(R.string.error_offline)
        return withContext(Dispatchers.Default) { block(c) }
    }

    private val oneAsks = Mutex()

    /** Runs a step that may need the device's password, and asks for it when it does. One answer serves all that wait for it. */
    suspend fun <T> withPassword(block: suspend (String?) -> T): T {
        try {
            return block(null)
        } catch (e: DeviceException) {
            if (!e.asksPassword) throw e
        }
        oneAsks.withLock {
            var sudo: String? = null
            while (true) {
                try {
                    return block(sudo)
                } catch (e: DeviceException) {
                    if (!e.asksPassword) throw e
                    sudo = askPassword(e.code == "wrong_password") ?: throw CancellationException("no password")
                }
            }
        }
    }

    private suspend fun askPassword(wrong: Boolean): String? {
        password.first { it == null }
        val ask = PasswordAsk(wrong)
        password.value = ask
        try {
            return ask.answer.await()
        } finally {
            password.value = null
        }
    }

    suspend fun refreshApps() = use { refreshApps(it) }

    private suspend fun refreshApps(c: Client) {
        val apps = c.apps()
        installed.value = apps
        Updates.remember(context, apps)
    }

    fun install(pkg: String, title: String) = launchTask(title, "install", pkg) { id ->
        follow(id, withPassword { sudo -> use { it.install(pkg, sudo) } })
    }

    fun remove(pkg: String, title: String) = launchTask(title, "remove", pkg) { id ->
        follow(id, withPassword { sudo -> use { it.remove(pkg, sudo) } })
    }

    /** Lets the device install a file of a GitHub repository. */
    fun fetch(repos: Repos, r: Repo, f: RepoFile) = launchTask(f.pkg.ifEmpty { f.name }, "install", f.pkg, f.api) { id ->
        // The address of a private file is valid for minutes only, so it is made when the device is about to use it.
        tasks.first { l -> l.none { it.id < id && !it.done } }
        follow(id, withPassword { sudo -> val url = repos.address(r, f); use { it.fetch(url, f.name, f.pkg, f.size, f.sha256, sudo) } })
    }

    fun send(uri: Uri) {
        val (name, size) = describe(uri)
        val deb = name.endsWith(".deb", true)
        launchTask(name, if (deb) "install" else "send") { id ->
            val length = if (size >= 0) size else throw UserException(R.string.error_file)
            val out = use { c ->
                needWifi(c)
                val input = context.contentResolver.openInputStream(uri) ?: throw UserException(R.string.error_file)
                input.use { c.upload(if (deb) "deb" else "file", name, length, it, ::askPassword) { p -> progress(id, (p * 100).toInt()) } }
            }
            out.job?.let { follow(id, it) }
        }
    }

    /** Sends a picture for the album and returns its id. */
    suspend fun sendPicture(kind: String, jpeg: ByteArray): String? = use { c ->
        needWifi(c)
        c.upload(kind, "$kind.jpg", jpeg.size.toLong(), jpeg.inputStream()).photo
    }

    private fun needWifi(c: Client) {
        if (c.kind == Transport.Kind.Bluetooth) throw UserException(R.string.error_needs_wifi)
    }

    private fun describe(uri: Uri): Pair<String, Long> {
        try {
            context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)?.use {
                if (it.moveToFirst()) return (it.getString(0) ?: "file") to (if (it.isNull(1)) -1L else it.getLong(1))
            }
        } catch (_: Exception) { // whatever the other app throws
        }
        return (uri.lastPathSegment ?: "file") to -1L
    }

    fun nameOf(uri: Uri) = describe(uri)

    private fun launchTask(title: String, kind: String, pkg: String = "", source: String = "", block: suspend (Int) -> Unit): Job {
        val id = nextTask++
        tasks.update { l -> l.filter { !it.done || it.error == null || it.pkg != pkg || pkg.isEmpty() } + Task(id, title, kind, pkg, source = source) }
        WorkService.start(context)
        return scope.launch {
            try {
                block(id)
                setTask(id) { it.copy(done = true, percent = 100) }
                if (kind != "send") runCatching { refreshApps() }
            } catch (_: CancellationException) {
                tasks.update { l -> l.filter { it.id != id } }
            } catch (e: Exception) {
                setTask(id) { it.copy(done = true, error = e) }
            }
        }
    }

    fun clearFinished() = tasks.update { l -> l.filter { !it.done } }

    private fun setTask(id: Int, f: (Task) -> Task) = tasks.update { l -> l.map { if (it.id == id) f(it) else it } }
    private fun progress(id: Int, percent: Int) = setTask(id) { if (it.percent == percent && !it.waiting) it else it.copy(percent = percent, waiting = false) }

    private val deviceJobs = MutableStateFlow<Map<Int, DeviceJob>>(emptyMap())

    /** After a new connection: a job that the device no longer knows was lost when it restarted. */
    private fun catchUp(list: List<DeviceJob>) = deviceJobs.update { old ->
        old.filterKeys { id -> list.none { it.id == id } }.mapValues { it.value.copy(state = "failed", error = "") } + list.associateBy { it.id }
    }

    private fun onJob(j: DeviceJob) = deviceJobs.update { it + (j.id to j) }

    /** Waits for a job on the device, also across a lost connection. */
    private suspend fun follow(task: Int, first: DeviceJob) {
        onJobIfNew(first)
        val end = deviceJobs.map { it[first.id] }.first { j ->
            if (j != null && j.state != "queued") progress(task, if (j.state == "downloading") j.percent else -1)
            j?.finished == true
        }
        if (end?.state == "failed") throw DeviceException("failed", end.error)
    }

    private fun onJobIfNew(j: DeviceJob) = deviceJobs.update { if (j.id in it) it else it + (j.id to j) }
}

fun bluetoothPermissions(): Array<String> = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.S) {
    arrayOf(Manifest.permission.BLUETOOTH_SCAN, Manifest.permission.BLUETOOTH_CONNECT)
} else {
    arrayOf(Manifest.permission.ACCESS_COARSE_LOCATION, Manifest.permission.ACCESS_FINE_LOCATION)
}

fun hasBluetoothPermission(context: Context) = bluetoothPermissions().all { has(context, it) }

fun has(context: Context, permission: String) = ContextCompat.checkSelfPermission(context, permission) == PackageManager.PERMISSION_GRANTED

/** Everything needed to reach a device. */
fun linkPermissions(): Array<String> = bluetoothPermissions() +
    (if (Build.VERSION.SDK_INT >= 37) arrayOf("android.permission.ACCESS_LOCAL_NETWORK") else emptyArray())
