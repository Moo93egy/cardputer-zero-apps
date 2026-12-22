package zerolink.app

import android.content.Context
import zerolink.core.DeviceException
import zerolink.core.UnknownKeyException
import java.io.IOException
import java.net.UnknownHostException

fun errorText(c: Context, e: Throwable): String = when (e) {
    is UserException -> c.getString(e.text)
    is UnknownKeyException -> c.getString(R.string.error_unknown_key)
    is DeviceException -> when (e.code) {
        "wrong_password" -> c.getString(R.string.error_password)
        "need_password" -> c.getString(R.string.error_password)
        "needs_wifi" -> c.getString(R.string.error_needs_wifi)
        "wrong_wifi_password" -> c.getString(R.string.error_wifi_password)
        "wifi_failed" -> c.getString(R.string.error_wifi)
        "unsupported" -> c.getString(R.string.error_old_zerolink)
        "busy" -> c.getString(R.string.error_busy)
        else -> e.message?.takeIf { it.isNotBlank() } ?: c.getString(R.string.error_failed)
    }
    is UnknownHostException -> c.getString(R.string.error_internet)
    is IOException -> c.getString(R.string.error_connection)
    else -> c.getString(R.string.error_failed)
}
