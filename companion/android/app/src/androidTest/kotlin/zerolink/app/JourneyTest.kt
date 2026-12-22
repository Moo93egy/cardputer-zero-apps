package zerolink.app

import android.content.Intent
import android.graphics.Bitmap
import android.os.ParcelFileDescriptor
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.semantics.SemanticsProperties
import androidx.compose.ui.test.ExperimentalTestApi
import androidx.compose.ui.test.SemanticsMatcher
import androidx.compose.ui.test.click
import androidx.compose.ui.test.hasClickAction
import androidx.compose.ui.test.hasScrollToNodeAction
import androidx.compose.ui.test.hasSetTextAction
import androidx.compose.ui.test.hasText
import androidx.compose.ui.test.junit4.createEmptyComposeRule
import androidx.compose.ui.test.onAllNodesWithContentDescription
import androidx.compose.ui.test.onAllNodesWithText
import androidx.compose.ui.test.onFirst
import androidx.compose.ui.test.onNodeWithContentDescription
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollToNode
import androidx.compose.ui.test.performTextClearance
import androidx.compose.ui.test.performTextInput
import androidx.compose.ui.test.performTouchInput
import androidx.core.net.toUri
import androidx.test.core.app.ActivityScenario
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import java.io.File
import okhttp3.Interceptor
import okhttp3.OkHttpClient
import okhttp3.Protocol
import okhttp3.Response
import okhttp3.ResponseBody.Companion.toResponseBody
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

private val QUEUE = listOf("pocket-sysmon", "muser", "cz-desk-mode")

/**
 * Uses the app the way a person does, against a device service in -mock mode.
 * Its pairing link comes from the instrumentation argument "link" (see scripts/emulator-test.sh).
 */
@OptIn(ExperimentalTestApi::class)
@RunWith(AndroidJUnit4::class)
class JourneyTest {
    @get:Rule val ui = createEmptyComposeRule()

    private val instrumentation = InstrumentationRegistry.getInstrumentation()
    private val context = instrumentation.targetContext
    private var shots = 0
    private val secret = SemanticsMatcher.keyIsDefined(SemanticsProperties.Password)

    private fun shell(command: String) =
        ParcelFileDescriptor.AutoCloseInputStream(instrumentation.uiAutomation.executeShellCommand(command)).use { it.readBytes().decodeToString() }

    private fun shot(name: String) {
        ui.waitForIdle()
        Thread.sleep(700) // pictures and the system's own animations
        val file = File(context.getExternalFilesDir("shots"), "%02d-%s.png".format(java.util.Locale.ROOT, ++shots, name))
        file.outputStream().use { instrumentation.uiAutomation.takeScreenshot().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    private fun wait(text: String, seconds: Long = 30) = try {
        ui.waitUntil("\"$text\" is shown", seconds * 1000) { ui.onAllNodesWithText(text).fetchSemanticsNodes().isNotEmpty() }
    } catch (e: Throwable) {
        shot("failed") // what was there instead
        android.util.Log.e("JourneyTest", "store: ${context.app.store.apps.value.size} apps", context.app.store.error.value)
        throw e
    }

    private fun tap(text: String) = ui.onAllNodesWithText(text).onFirst().performClick()
    private fun scrollTo(text: String) = ui.onAllNodes(hasScrollToNodeAction()).onFirst().performScrollToNode(hasText(text))
    private fun back() = ui.onNodeWithContentDescription("Back").performClick()

    private fun gitHub(chain: Interceptor.Chain, asked: MutableList<String>): Response {
        val q = chain.request()
        asked += q.url.host
        val path = q.url.encodedPath.removePrefix("/repos/me/tool")
        val file = """"name":"demo-app_1.0_arm64.deb","size":4096"""
        val (code, body) = when {
            q.header("Authorization") != "Bearer made-up" -> 404 to "{}"
            path == "" -> 200 to """{"default_branch":"main"}"""
            path == "/releases" -> 200 to
                """[{"tag_name":"v1.0","published_at":"2026-12-20T10:00:00Z","assets":[{$file,"url":"https://api.github.com/repos/me/tool/releases/assets/7"}]}]"""
            path == "/git/trees/main" -> 200 to """{"tree":[{"path":"dist/other-tool_0.3_arm64.deb","type":"blob","size":81920}]}"""
            path == "/releases/assets/7" -> 302 to ""
            else -> 404 to "{}"
        }
        return Response.Builder().request(q).protocol(Protocol.HTTP_1_1).code(code).message("-").body(body.toResponseBody())
            .apply { if (code == 302) header("Location", "https://files.example/demo?for=minutes") }.build()
    }

    @Test
    fun journey() {
        for (p in linkPermissions()) instrumentation.uiAutomation.grantRuntimePermission(context.packageName, p)
        val launch = Intent(context, MainActivity::class.java)
        ActivityScenario.launch<MainActivity>(launch).use {
            wait("Connect your Zero")
            shot("device-new")
            tap("Apps")
            wait("Weekly picks", 60)
            Thread.sleep(6000) // pictures
            shot("apps")
            tap("Me")
            shot("me")
        }

        val link = InstrumentationRegistry.getArguments().getString("link") ?: error("no pairing link")
        ActivityScenario.launch<MainActivity>(launch.setAction(Intent.ACTION_VIEW).setData(link.toUri())).use {
            wait("Connect this device?")
            shot("pair")
            tap("Connect")
            wait("Connected over Wi-Fi")
            shot("device")
            scrollTo("Power")
            shot("device-tools")

            // Wi-Fi, first with a wrong password
            scrollTo("Wi-Fi")
            ui.onAllNodesWithText("Wi-Fi").onFirst().performClick()
            wait("Workshop")
            shot("wifi")
            for ((password, answer) in listOf("not-right" to "The Wi-Fi password is not right.", "password" to "Your Zero is on the network.")) {
                wait("Workshop")
                tap("Workshop")
                ui.onNode(hasSetTextAction()).performTextInput(password)
                tap("Connect")
                wait(answer)
            }
            back()

            // What the device is busy with
            scrollTo("Details")
            tap("Details")
            wait("Load (1, 5, 15 min)")
            shot("resources")
            scrollTo("What uses the memory")
            shot("resources-2")
            back()

            // Install from the list, with a tap just beside the small button, a wrong and then the right password
            tap("Apps")
            wait("Weekly picks", 60)
            ui.onNode(hasSetTextAction()).performTextInput("Freedoom Zero")
            shell("input keyevent KEYCODE_ESCAPE")
            wait("Freedoom Zero")
            ui.onAllNodes(hasText("Install") and hasClickAction()).onFirst().performTouchInput { click(Offset(width / 2f, 4f)) }
            wait("Password of your Zero")
            ui.onNode(secret).performTextInput("wrong")
            tap("Next")
            wait("The password is not right.")
            shot("password")
            ui.onNode(secret).performTextInput("zero")
            tap("Next")
            ui.waitUntil("the list tells what happens", 30_000) {
                ui.onAllNodes(hasText("Downloading", substring = true) or hasText("Installing…")).fetchSemanticsNodes().isNotEmpty()
            }
            shot("list-installing")
            wait("Installed", 60)
            assertEquals(1, context.app.link.installed.value.orEmpty().count { it.pkg == "0freedoom" })
            assertEquals(emptyList<Any>(), ui.onAllNodesWithContentDescription("Save").fetchSemanticsNodes())
            ui.onAllNodes(hasText("Freedoom Zero") and !hasSetTextAction()).onFirst().performClick()
            ui.waitUntil("the app's page is open", 10_000) { ui.onAllNodesWithContentDescription("Save").fetchSemanticsNodes().isNotEmpty() }
            Thread.sleep(3000)
            shot("app-installed")

            // Remove asks first; no is no
            tap("Remove")
            wait("Remove Freedoom Zero?")
            tap("Cancel")
            assertEquals(0, context.app.link.tasks.value.count { it.kind == "remove" })
            back()

            // A private GitHub repository. The answers are made up, so that the test needs neither GitHub nor a token.
            val asked = java.util.Collections.synchronizedList(mutableListOf<String>())
            context.app.repos.http = OkHttpClient.Builder().addInterceptor { gitHub(it, asked) }.build()
            ui.onNode(hasSetTextAction()).performTextClearance()
            wait("GitHub repos")
            tap("GitHub repos")
            tap("Add a repository")
            ui.onNode(hasText("owner/name or the address") and hasSetTextAction()).performTextInput("https://github.com/me/tool")
            tap("Save")
            wait("GitHub shows no such repository. If it is private, add a token.")
            ui.onNode(secret).performTextInput("made-up")
            shot("repo-add")
            tap("Save")
            wait("Release v1.0")
            shot("repo")
            tap("Install")
            wait("Reinstall", 60)
            assertEquals(1, context.app.link.installed.value.orEmpty().count { it.pkg == "demo-app" && it.removable })
            assertEquals(listOf("api.github.com"), asked.distinct())
            shot("repo-installed")
            back()
            back()
            tap("Me")
            shot("me-connected")

            // Several at once: one runs, the others say that they wait, and all of them end
            tap("Zero")
            instrumentation.runOnMainSync { for (i in 1..3) context.app.link.install(QUEUE[i - 1], "Queued $i") }
            wait("Waiting")
            shot("queue")
            ui.waitUntil("all are installed", 60_000) { context.app.link.tasks.value.none { !it.done } }
            assertEquals(emptyList<Throwable>(), context.app.link.tasks.value.mapNotNull { it.error })
        }

        // Light, and Arabic from right to left
        instrumentation.runOnMainSync { context.app.settings.setLook(Look.Light) }
        ActivityScenario.launch<MainActivity>(Intent(context, MainActivity::class.java)).use {
            wait("Connected over Wi-Fi")
            shot("light-device")
            tap("Apps")
            Thread.sleep(3000)
            shot("light-apps")
        }
        instrumentation.runOnMainSync { context.app.settings.setLook(Look.Dark) }
        shell("cmd locale set-app-locales ${context.packageName} --user 0 --locales ar")
        Thread.sleep(1500)
        ActivityScenario.launch<MainActivity>(Intent(context, MainActivity::class.java)).use {
            wait("متصل عبر الواي فاي")
            shot("arabic-device")
            tap("التطبيقات")
            Thread.sleep(3000)
            shot("arabic-apps")
        }
        shell("cmd locale set-app-locales ${context.packageName} --user 0 --locales en")
    }
}
