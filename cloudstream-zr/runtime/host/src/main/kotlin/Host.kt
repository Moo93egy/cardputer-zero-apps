// Runs CloudStream extensions for CloudStream ZR.
//
// The app starts this program, writes one JSON request per line to stdin and
// reads one JSON answer per line from stdout. Requests run one after the
// other. See runtime/PROTOCOL.md.
package cszr

import com.lagradost.cloudstream3.APIHolder
import com.lagradost.cloudstream3.AnimeLoadResponse
import com.lagradost.cloudstream3.Episode
import com.lagradost.cloudstream3.EpisodeResponse
import com.lagradost.cloudstream3.LiveStreamLoadResponse
import com.lagradost.cloudstream3.LoadResponse
import com.lagradost.cloudstream3.MainAPI
import com.lagradost.cloudstream3.MainPageRequest
import com.lagradost.cloudstream3.MovieLoadResponse
import com.lagradost.cloudstream3.SearchResponse
import com.lagradost.cloudstream3.TorrentLoadResponse
import com.lagradost.cloudstream3.TvSeriesLoadResponse
import com.lagradost.cloudstream3.utils.ExtractorLink
import com.lagradost.cloudstream3.utils.ExtractorLinkPlayList
import com.lagradost.cloudstream3.utils.ExtractorLinkType
import kotlinx.coroutines.TimeoutCancellationException
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeout
import kotlinx.serialization.json.Json
import kotlinx.serialization.json.JsonArray
import kotlinx.serialization.json.JsonElement
import kotlinx.serialization.json.JsonObject
import kotlinx.serialization.json.JsonObjectBuilder
import kotlinx.serialization.json.addJsonObject
import kotlinx.serialization.json.buildJsonArray
import kotlinx.serialization.json.buildJsonObject
import kotlinx.serialization.json.intOrNull
import kotlinx.serialization.json.jsonArray
import kotlinx.serialization.json.jsonObject
import kotlinx.serialization.json.jsonPrimitive
import kotlinx.serialization.json.put
import kotlinx.serialization.json.putJsonArray
import kotlinx.serialization.json.putJsonObject
import java.io.File
import java.io.PrintStream
import java.util.Collections

private const val DEFAULT_TIMEOUT_MS = 45_000L

/** What a request got wrong, in words for the person using the app. */
class RequestError(message: String) : Exception(message)

fun main() {
    // Extensions may print; keep stdout for the answers only.
    val answers = PrintStream(java.io.FileOutputStream(java.io.FileDescriptor.out), true, "UTF-8")
    System.setOut(System.err)

    val host = Host()
    answers.println("""{"ready":true}""")
    for (line in System.`in`.bufferedReader(Charsets.UTF_8).lineSequence()) {
        if (line.isBlank()) continue
        answers.println(host.answer(line))
    }
    // Extensions can leave threads running.
    Runtime.getRuntime().halt(0)
}

class Host {
    private val providers = mutableListOf<MainAPI>()

    fun answer(line: String): String {
        var id = 0
        return try {
            val request = Json.parseToJsonElement(line).jsonObject
            id = request["id"]?.jsonPrimitive?.intOrNull ?: 0
            val result = runBlocking { handle(request) }
            buildJsonObject {
                put("id", id)
                put("ok", true)
                result.forEach { (key, value) -> put(key, value) }
            }.toString()
        } catch (e: Throwable) {
            System.err.println("request $id failed")
            e.printStackTrace()
            buildJsonObject {
                put("id", id)
                put("ok", false)
                put("error", describe(e))
            }.toString()
        }
    }

    private suspend fun handle(request: JsonObject): JsonObject = when (val cmd = request.text("cmd")) {
        "load" -> load(request["jars"]!!.jsonArray.map { it.jsonPrimitive.content })
        "home" -> home(provider(request), request.int("section") ?: 0, request.int("page") ?: 1)
        "search" -> search(provider(request), request.text("query"), request.int("page") ?: 1)
        "open" -> open(provider(request), request.text("url"))
        "links" -> links(provider(request), request.text("data"))
        else -> throw RequestError("Unknown request $cmd")
    }

    private fun provider(request: JsonObject): MainAPI {
        val key = request.text("provider")
        return providers.firstOrNull { it.key() == key }
            ?: throw RequestError("This extension is not installed")
    }

    private fun load(jars: List<String>): JsonObject {
        initNewPipe()
        val failed = mutableListOf<Pair<String, String>>()
        for (jar in jars) {
            val before = APIHolder.allProviders.toList()
            try {
                loadExtension(File(jar))
            } catch (e: Throwable) {
                System.err.println("cannot load $jar")
                e.printStackTrace()
                failed += jar to describe(e)
            }
            providers += APIHolder.allProviders.toList().filter { it !in before }
        }
        return buildJsonObject {
            putJsonArray("providers") {
                for (api in providers) addJsonObject {
                    put("key", api.key())
                    put("name", api.name)
                    put("lang", api.lang)
                    put("jar", api.sourcePlugin)
                    put("types", JsonArray(api.supportedTypes.map { string(it.name) }))
                    put("sections", JsonArray(if (api.hasMainPage) api.mainPage.map { string(it.name) } else emptyList()))
                }
            }
            putJsonArray("failed") {
                for ((jar, error) in failed) addJsonObject {
                    put("jar", jar)
                    put("error", error)
                }
            }
        }
    }

    private suspend fun home(api: MainAPI, section: Int, page: Int): JsonObject {
        val data = api.mainPage.getOrNull(section) ?: throw RequestError("No such section")
        val response = limited(api.getMainPageTimeoutMs) {
            api.getMainPage(page, MainPageRequest(data.name, data.data, data.horizontalImages))
        }
        return buildJsonObject {
            putJsonArray("rows") {
                for (row in response?.items.orEmpty()) addJsonObject {
                    put("name", row.name)
                    put("wide", row.isHorizontalImages)
                    put("items", items(row.list))
                }
            }
            put("more", response?.hasNext ?: false)
        }
    }

    private suspend fun search(api: MainAPI, query: String, page: Int): JsonObject {
        val response = limited(api.searchTimeoutMs) { api.search(query, page) }
        return buildJsonObject {
            put("items", items(response?.items.orEmpty()))
            put("more", response?.hasNext ?: false)
        }
    }

    private suspend fun open(api: MainAPI, url: String): JsonObject {
        val r = limited(api.loadTimeoutMs) { api.load(url) }
            ?: throw RequestError("${api.name} has no details for this title")
        return buildJsonObject {
            put("name", r.name)
            put("url", r.url)
            put("type", r.type.name)
            put("poster", r.posterUrl)
            put("backdrop", r.backgroundPosterUrl)
            headers("posterHeaders", r.posterHeaders)
            put("plot", r.plot)
            put("year", r.year)
            put("minutes", r.duration)
            put("score", r.score?.toStringNull(minScore = 0.1, maxScore = 10, decimals = 1))
            put("comingSoon", r.comingSoon)
            put("tags", JsonArray(r.tags.orEmpty().map(::string)))
            put("cast", JsonArray(r.actors.orEmpty().map { string(it.actor.name) }))
            put("similar", items(r.recommendations.orEmpty()))
            content(r)
        }
    }

    /** What there is to play: "data" for one video, "episodes" for a series. */
    private fun JsonObjectBuilder.content(r: LoadResponse) {
        when (r) {
            is MovieLoadResponse -> put("data", r.dataUrl)
            is LiveStreamLoadResponse -> {
                put("data", r.dataUrl)
                put("live", true)
            }
            is TvSeriesLoadResponse -> put("episodes", episodes(r.episodes, null))
            is AnimeLoadResponse -> put("episodes", JsonArray(r.episodes.flatMap { (dub, list) ->
                episodes(list, dub.name.takeIf { r.episodes.size > 1 })
            }))
            is TorrentLoadResponse -> throw RequestError("Torrents are not supported")
        }
        if (r is EpisodeResponse) putJsonArray("seasons") {
            for (season in r.seasonNames.orEmpty()) addJsonObject {
                put("season", season.season)
                put("name", season.name)
            }
        }
    }

    private fun episodes(list: List<Episode>, version: String?) = buildJsonArray {
        for (e in list) addJsonObject {
            put("data", e.data)
            put("name", e.name)
            put("season", e.season)
            put("episode", e.episode)
            put("poster", e.posterUrl)
            put("plot", e.description)
            put("minutes", e.runTime)
            put("version", version)
        }
    }

    private suspend fun links(api: MainAPI, data: String): JsonObject {
        // Extensions call back from several threads.
        val links = Collections.synchronizedList(mutableListOf<ExtractorLink>())
        val subtitles = Collections.synchronizedList(mutableListOf<JsonObject>())
        var problem: Throwable? = null
        try {
            limited(api.loadLinksTimeoutMs) {
                api.loadLinks(data, false, { subtitle ->
                    subtitles += buildJsonObject {
                        put("lang", subtitle.lang)
                        put("url", subtitle.url)
                        headers("headers", subtitle.headers)
                    }
                }, { links += it })
            }
        } catch (e: Throwable) {
            problem = e // the links found before it are still good
        }
        val found = links.toList()
        val playable = found.filter {
            it !is ExtractorLinkPlayList && it.type != ExtractorLinkType.TORRENT &&
                it.type != ExtractorLinkType.MAGNET
        }
        if (playable.isEmpty()) {
            problem?.let { throw it }
            throw RequestError(
                if (found.isEmpty()) "${api.name} found no video" else "Only torrents here, which are not supported"
            )
        }
        return buildJsonObject {
            putJsonArray("links") {
                for (link in playable.distinctBy { it.url }) addJsonObject {
                    put("name", link.name)
                    put("url", link.url)
                    put("quality", link.quality)
                    put("type", link.type.name)
                    headers("headers", link.getAllHeaders())
                    putJsonArray("audio") {
                        for (track in link.audioTracks) addJsonObject {
                            put("url", track.url)
                            headers("headers", track.headers)
                        }
                    }
                }
            }
            put("subtitles", JsonArray(subtitles.toList()))
        }
    }

    private fun items(list: List<SearchResponse>) = buildJsonArray {
        for (item in list) addJsonObject {
            put("name", item.name)
            put("url", item.url)
            put("type", item.type?.name)
            put("poster", item.posterUrl)
            headers("posterHeaders", item.posterHeaders)
        }
    }

    private suspend fun <T> limited(wanted: Long?, block: suspend () -> T): T =
        withTimeout((wanted ?: DEFAULT_TIMEOUT_MS).coerceIn(5_000L, 90_000L)) { block() }
}

/** Two extensions can use the same name, so the jar is part of the key. */
private fun MainAPI.key() = File(sourcePlugin.orEmpty()).nameWithoutExtension + "/" + name

private fun string(value: String): JsonElement = kotlinx.serialization.json.JsonPrimitive(value)

private fun JsonObjectBuilder.headers(name: String, headers: Map<String, String>?) {
    if (!headers.isNullOrEmpty()) putJsonObject(name) { headers.forEach { (k, v) -> put(k, v) } }
}

private fun JsonObject.text(name: String) =
    this[name]?.jsonPrimitive?.content ?: throw RequestError("$name is missing")

private fun JsonObject.int(name: String) = this[name]?.jsonPrimitive?.intOrNull

fun describe(e: Throwable): String = when (e) {
    is RequestError -> e.message!!
    is TimeoutCancellationException -> "The source took too long to answer"
    is java.net.UnknownHostException -> "Cannot reach ${e.message?.substringBefore(':')}"
    is java.net.SocketTimeoutException -> "The source took too long to answer"
    is OutOfMemoryError -> "Not enough memory for this extension"
    is NoClassDefFoundError, is ClassNotFoundException, is NoSuchMethodError, is NoSuchFieldError ->
        if (e.message.orEmpty().replace('/', '.').contains("android")) "This extension needs Android"
        else "This extension needs parts of CloudStream that CloudStream ZR does not have"
    is NotImplementedError -> "This source does not support that"
    else -> e.message?.lineSequence()?.first()?.take(160)?.ifBlank { null } ?: e.javaClass.simpleName
}
