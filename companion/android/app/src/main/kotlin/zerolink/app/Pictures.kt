package zerolink.app

import android.content.Context
import android.graphics.Bitmap
import android.graphics.Canvas
import android.graphics.Matrix
import android.graphics.Paint
import android.net.Uri
import androidx.core.graphics.createBitmap
import coil3.SingletonImageLoader
import coil3.request.ImageRequest
import coil3.request.SuccessResult
import coil3.request.allowHardware
import coil3.toBitmap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import kotlin.math.max

/** Pictures for the device's 320x170 screen. */
object Pictures {
    private const val W = 320
    private const val H = 170

    fun thumb(c: Context, device: String, id: String) = File(c.filesDir, "album/$device/$id.jpg")

    private suspend fun load(c: Context, data: Any, size: Int): Bitmap {
        val r = SingletonImageLoader.get(c).execute(ImageRequest.Builder(c).data(data).size(size).allowHardware(false).build())
        return (r as? SuccessResult)?.image?.toBitmap() ?: throw IOException("This picture could not be read.")
    }

    fun jpeg(b: Bitmap): ByteArray = ByteArrayOutputStream().also { b.compress(Bitmap.CompressFormat.JPEG, 92, it) }.toByteArray()

    /** Fills [w] x [h] with the middle of [b]. */
    private fun fill(b: Bitmap, w: Int, h: Int): Bitmap {
        val out = createBitmap(w, h)
        val k = max(w.toFloat() / b.width, h.toFloat() / b.height)
        val m = Matrix().apply {
            setScale(k, k)
            postTranslate((w - b.width * k) / 2, (h - b.height * k) / 2)
        }
        Canvas(out).drawBitmap(b, m, Paint(Paint.FILTER_BITMAP_FLAG or Paint.ANTI_ALIAS_FLAG))
        return out
    }

    suspend fun forScreen(c: Context, uri: Uri): ByteArray = withContext(Dispatchers.IO) { jpeg(fill(load(c, uri, 960), W, H)) }
}
