package zerolink.core

import kotlinx.coroutines.CoroutineScope
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.delay
import kotlinx.coroutines.runBlocking
import java.io.File
import java.net.InetSocketAddress
import java.net.ServerSocket
import java.net.Socket
import kotlin.io.path.createTempDirectory
import kotlin.random.Random
import kotlin.test.Test
import kotlin.test.assertContentEquals
import kotlin.test.assertEquals
import kotlin.test.assertFailsWith
import kotlin.test.assertNotNull
import kotlin.test.assertNull
import kotlin.test.assertTrue

class CoreTest {
    @Test
    fun versions() {
        val sorted = listOf("0.9~rc1", "0.9", "1.0-1", "1.0-2", "1.0a", "1.0.1", "1.2", "1.10", "1:0.1")
        assertEquals(sorted, sorted.shuffled(Random(3)).sortedWith(DebVersion))
        assertEquals(0, DebVersion.compare("1.01", "1.1"))
    }

    @Test
    fun links() {
        val l = assertNotNull(PairLink.parse("zerolink://pair?h=192.0.2.2&i=64929805506f66e2&n=Cardputer+Zero&p=8637&s=dyJhYjQW5OxsUIiD0QXCQQ&v=1"))
        assertEquals("Cardputer Zero", l.name)
        assertEquals("ZeroLink-66E2", l.bluetoothName)
        for (bad in listOf("", "https://example.com", "zerolink://pair?v=1", "zerolink://pair?h=&i=xyz&s=dyJhYjQW5OxsUIiD0QXCQQ&v=1")) assertNull(PairLink.parse(bad), bad)
    }

    @Test
    fun repositories() {
        assertEquals(Repo("a-b", "c.d"), GitHub.parse(" https://github.com/a-b/c.d.git "))
        assertEquals(Repo("a", "b"), GitHub.parse("a/b"))
        assertEquals(Repo("a", "b"), GitHub.parse("git@github.com:a/b.git"))
        assertEquals(Repo("a", "b"), GitHub.parse("github.com/a/b/releases/tag/v1"))
        assertEquals(Repo("a", "b", "claude/x+y"), GitHub.parse("https://github.com/a/b/tree/claude/x+y?tab=readme#top"))
        for (bad in listOf("", "a", "https://gitlab.com/a/b", "a/..", "a b/c", "https://github.com/a")) assertNull(GitHub.parse(bad), bad)
    }

    @Test
    fun repositoryFiles() {
        val r = Repo("a", "b")
        val tree = """{"tree":[{"path":"dist/KeeZero_0.1.0_rev1_arm64.deb","type":"blob","size":5},{"path":"x/y_1.0_amd64.deb","type":"blob"},
            {"path":"my app/tool.deb","type":"blob","size":7},{"path":"README.md","type":"blob"},{"path":"dir.deb","type":"tree"}]}"""
        val (a, b) = GitHub.parseFiles(r, "claude/one", tree).also { assertEquals(2, it.size) }
        assertEquals(listOf("keezero", "0.1.0_rev1"), listOf(a.pkg, a.version))
        assertEquals("https://api.github.com/repos/a/b/contents/dist/KeeZero_0.1.0_rev1_arm64.deb?ref=claude%2Fone", a.api)
        assertEquals("https://raw.githubusercontent.com/a/b/claude/one/my%20app/tool.deb", b.web)
        assertEquals("", b.pkg)

        val releases = """[{"tag_name":"v2","published_at":"2026-12-01T10:00:00Z","assets":[
            {"name":"tool_2.0_arm64.deb","size":9,"url":"https://api.github.com/repos/a/b/releases/assets/1","browser_download_url":"https://github.com/x","digest":"sha256:ab"},
            {"name":"tool_2.0_armhf.deb","url":"https://api.github.com/repos/a/b/releases/assets/2"},
            {"name":"evil_1_arm64.deb","url":"https://example.com/"}]},{"tag_name":"v1","assets":[]}]"""
        val one = GitHub.parseReleases(releases).single()
        assertEquals(listOf("tool", "2.0", "ab"), one.files.single().let { listOf(it.pkg, it.version, it.sha256) })
    }

    @Test
    fun fragments() {
        for (n in listOf(0, 1, 18, 19, 20, 38, 5000)) {
            val m = Random.nextBytes(n)
            val parts = Fragments.split(m, 20)
            assertTrue(parts.all { it.size <= 20 })
            val j = Fragments.Joiner()
            parts.dropLast(1).forEach { assertNull(j.add(it)) }
            assertContentEquals(m, j.add(parts.last()))
        }
    }

    @Test
    fun hkdf() { // RFC 5869, test case 1
        val hex = { s: String -> s.chunked(2).map { it.toInt(16).toByte() }.toByteArray() }
        assertContentEquals(
            hex("3cb25f25faacd57a90434f64d0362f2a2d2d0a90cf1a5a4c5db02d56ecc4c5bf34007208d5b887185865"),
            Channel.hkdf(hex("0b".repeat(22)), hex("000102030405060708090a0b0c"), hex("f0f1f2f3f4f5f6f7f8f9"), 42),
        )
    }

    /** Talks to the real device service, which must agree on every byte of the protocol. */
    @Test
    fun againstTheDeviceService() {
        val bin = System.getenv("ZEROLINK_BIN") ?: return println("ZEROLINK_BIN is not set: skipped")
        val dir = createTempDirectory("zerolink").toFile()
        val port = ServerSocket(0).use { it.localPort }
        val registry = File(dir, "registry.json").apply {
            writeText("""{"apps":[{"title":"Clock","version":"1.2","download":{"package":"clock","url":"https://x/c.deb","sha256":"0"}}]}""")
        }
        val service = ProcessBuilder(bin, "serve", "-mock", "-no-ble", "-dir", dir.path, "-port", "$port", "-registry", registry.path).inheritIO().start()
        try {
            repeat(50) { if (runCatching { Socket().use { s -> s.connect(InetSocketAddress("127.0.0.1", port), 100) } }.isFailure) Thread.sleep(100) }
            fun link() = PairLink.parse(ProcessBuilder(bin, "link", "-dir", dir.path).start().inputStream.bufferedReader().readText())!!
            runBlocking {
                val scope = CoroutineScope(Dispatchers.IO)
                fun open(id: String, key: ByteArray) = Client(Channel.open(TcpTransport("127.0.0.1", port), id, key), scope)
                assertFailsWith<UnknownKeyException> { open("nobody", ByteArray(32)) }
                assertFailsWith<java.io.IOException> { link(); open("pair", ByteArray(16)).pair("Eve") }
                val paired = open("pair", link().secret).use { it.pair("Test phone") }
                open(paired.phone, B64.decode(paired.key)).use { c ->
                    assertEquals(82, c.status().battery)
                    assertEquals(4, c.scanWifi().size)
                    assertEquals("wrong_wifi_password", assertFailsWith<DeviceException> { c.connectWifi("Workshop", "x") }.code)
                    assertTrue(assertFailsWith<DeviceException> { c.install("clock") }.asksPassword)
                    c.install("clock", "zero")
                    while (c.jobList().last().state != "done") delay(200)
                    assertEquals("1.2", c.apps().first { it.pkg == "clock" }.version)
                    val data = Random.nextBytes(300_000)
                    var progress = 0f
                    val path = c.upload("file", "a b.bin", data.size.toLong(), data.inputStream(), progress = { progress = it }).path
                    assertContentEquals(data, File(path!!).readBytes())
                    assertEquals(1f, progress)
                    var asked = 0
                    assertEquals("bad_request", assertFailsWith<DeviceException> {
                        c.upload("deb", "x.deb", 4, "junk".byteInputStream(), askSudo = { asked++; "zero" })
                    }.code)
                    assertEquals(0, asked) // the password is still remembered
                    assertEquals("Test phone", c.phones().single { it.self }.name)
                }
            }
        } finally {
            service.destroy()
            dir.deleteRecursively()
        }
    }
}
