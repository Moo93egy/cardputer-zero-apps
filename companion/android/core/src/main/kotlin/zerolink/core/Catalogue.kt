package zerolink.core

import kotlinx.serialization.Serializable
import java.net.URI
import java.net.URLDecoder

/** What the QR code on the device says. */
data class PairLink(val device: String, val name: String, val secret: ByteArray, val host: String, val port: Int) {
    val bluetoothName get() = bluetoothName(device)

    companion object {
        fun bluetoothName(device: String) = "ZeroLink-" + device.takeLast(4).uppercase()

        /** Returns null when [text] is some other code. */
        fun parse(text: String): PairLink? = try {
            val uri = URI(text.trim())
            val q = uri.rawQuery.orEmpty().split('&').associate {
                it.substringBefore('=') to URLDecoder.decode(it.substringAfter('=', ""), "UTF-8")
            }
            val secret = B64.decode(q.getValue("s"))
            val device = q.getValue("i").lowercase()
            require(uri.scheme == "zerolink" && uri.host == "pair" && q["v"] == "1" && secret.size == 16)
            require(device.length == 16 && device.all { it in "0123456789abcdef" })
            PairLink(device, q["n"].orEmpty().take(40).ifBlank { "Cardputer Zero" }, secret, q["h"].orEmpty(), q["p"]?.toIntOrNull()?.takeIf { it in 1..65535 } ?: 8637)
        } catch (_: Exception) {
            null
        }
    }
}

@Serializable
data class Author(val display_name: String = "", val github: String = "")

@Serializable
data class Download(val `package`: String = "", val url: String = "", val size: Long = 0)

@Serializable
data class LocalText(val title: String? = null, val summary: String? = null, val description: String? = null)

@Serializable
data class StoreApp(
    val title: String = "", val summary: String = "", val description: String = "", val share_code: String = "",
    val categories: List<String> = emptyList(), val author: Author = Author(), val version: String = "",
    val published_at: String = "", val updated_at: String = "", val license: String? = null, val source_repo: String? = null,
    val download: Download = Download(), val icon: String? = null, val screenshots: List<String> = emptyList(),
    val permissions: Map<String, Boolean> = emptyMap(), val install_count: Int? = null,
) {
    val pkg get() = download.`package`
}

@Serializable
data class Catalogue(val generated_at: String = "", val apps: List<StoreApp> = emptyList()) {
    companion object {
        const val URL = "https://cardputer.cc/generated/registry.json"
        fun parse(text: String): Catalogue = json.decodeFromString<Catalogue>(text).let { c -> c.copy(apps = c.apps.filter { it.pkg.isNotEmpty() }) }
    }
}

/** Compares versions the way dpkg does. */
object DebVersion : Comparator<String> {
    override fun compare(a: String, b: String): Int {
        fun epoch(v: String) = if (':' in v) v.substringBefore(':').toIntOrNull() ?: 0 else 0
        fun rest(v: String) = v.substringAfter(':')
        fun upstream(v: String) = rest(v).let { if ('-' in it) it.substringBeforeLast('-') else it }
        fun revision(v: String) = rest(v).let { if ('-' in it) it.substringAfterLast('-') else "" }
        epoch(a).compareTo(epoch(b)).let { if (it != 0) return it }
        part(upstream(a), upstream(b)).let { if (it != 0) return it }
        return part(revision(a), revision(b))
    }

    private fun weight(c: Char?): Int = when {
        c == null || c in '0'..'9' -> 0
        c == '~' -> -1
        c.isLetter() -> c.code
        else -> c.code + 256
    }

    private fun part(a: String, b: String): Int {
        var i = 0
        var j = 0
        while (i < a.length || j < b.length) {
            while ((i < a.length && a[i] !in '0'..'9') || (j < b.length && b[j] !in '0'..'9')) {
                val d = weight(a.getOrNull(i)) - weight(b.getOrNull(j))
                if (d != 0) return d
                i++
                j++
            }
            val x = a.drop(i).takeWhile { it in '0'..'9' }
            val y = b.drop(j).takeWhile { it in '0'..'9' }
            i += x.length
            j += y.length
            val p = x.trimStart('0')
            val q = y.trimStart('0')
            if (p.length != q.length) return p.length - q.length
            p.compareTo(q).let { if (it != 0) return it }
        }
        return 0
    }
}
