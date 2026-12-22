package zerolink.app

import android.content.Intent
import android.graphics.Bitmap
import android.os.ParcelFileDescriptor
import androidx.compose.ui.test.ExperimentalTestApi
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
import androidx.compose.ui.test.performTextInput
import androidx.core.net.toUri
import androidx.test.core.app.ActivityScenario
import androidx.test.ext.junit.runners.AndroidJUnit4
import androidx.test.platform.app.InstrumentationRegistry
import org.junit.Assert.assertEquals
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith
import java.io.File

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

    private fun shell(command: String) =
        ParcelFileDescriptor.AutoCloseInputStream(instrumentation.uiAutomation.executeShellCommand(command)).use { it.readBytes().decodeToString() }

    private fun shot(name: String) {
        ui.waitForIdle()
        Thread.sleep(700) // pictures and the system's own animations
        val file = File(context.getExternalFilesDir("shots"), "%02d-%s.png".format(java.util.Locale.ROOT, ++shots, name))
        file.outputStream().use { instrumentation.uiAutomation.takeScreenshot().compress(Bitmap.CompressFormat.PNG, 100, it) }
    }

    private fun wait(text: String, seconds: Long = 30) =
        ui.waitUntil("\"$text\" is shown", seconds * 1000) { ui.onAllNodesWithText(text).fetchSemanticsNodes().isNotEmpty() }

    private fun tap(text: String) = ui.onAllNodesWithText(text).onFirst().performClick()
    private fun scrollTo(text: String) = ui.onAllNodes(hasScrollToNodeAction()).onFirst().performScrollToNode(hasText(text))
    private fun back() = ui.onNodeWithContentDescription("Back").performClick()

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

            // The badge
            scrollTo("Badge")
            tap("Badge")
            wait("Title or nickname")
            for ((label, text) in listOf("Name" to "Osama", "Title or nickname" to "Maker", "A few words" to "Cardputer Zero apps")) {
                ui.onNode(hasText(label) and hasSetTextAction()).performTextInput(text)
            }
            shot("badge")
            scrollTo("Show on my Zero")
            tap("Show on my Zero")
            wait("Your badge is on your Zero.")
            back()

            // Install an app, with a wrong and then the right password of the device
            tap("Apps")
            wait("Weekly picks", 60)
            ui.onNode(hasSetTextAction()).performTextInput("Freedoom Zero")
            shell("input keyevent KEYCODE_ESCAPE")
            wait("Freedoom Zero")
            ui.onAllNodes(hasText("Freedoom Zero") and !hasSetTextAction()).onFirst().performClick()
            ui.waitUntil("the app's page is open", 10_000) { ui.onAllNodesWithContentDescription("Save").fetchSemanticsNodes().isNotEmpty() }
            Thread.sleep(3000)
            shot("app")
            tap("Install")
            wait("Password of your Zero")
            ui.onNode(hasSetTextAction()).performTextInput("wrong")
            tap("Next")
            wait("The password is not right.")
            shot("password")
            ui.onNode(hasSetTextAction()).performTextInput("zero")
            tap("Next")
            wait("Installed", 60)
            assertEquals(1, context.app.link.installed.value.orEmpty().count { it.pkg == "0freedoom" })
            shot("app-installed")

            // Remove asks first; no is no
            tap("Remove")
            wait("Remove Freedoom Zero?")
            tap("Cancel")
            assertEquals(0, context.app.link.tasks.value.count { it.kind == "remove" })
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
