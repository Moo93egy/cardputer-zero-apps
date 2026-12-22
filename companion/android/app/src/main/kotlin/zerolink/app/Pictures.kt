package zerolink.app

import android.content.Context
import android.graphics.Bitmap
import android.graphics.BitmapShader
import android.graphics.Canvas
import android.graphics.LinearGradient
import android.graphics.Matrix
import android.graphics.Paint
import android.graphics.RectF
import android.graphics.Shader
import android.graphics.Typeface
import android.net.Uri
import android.text.Layout
import android.text.StaticLayout
import android.text.TextDirectionHeuristics
import android.text.TextPaint
import android.text.TextUtils
import androidx.core.content.edit
import androidx.core.content.res.ResourcesCompat
import androidx.core.graphics.createBitmap
import coil3.SingletonImageLoader
import coil3.request.ImageRequest
import coil3.request.SuccessResult
import coil3.request.allowHardware
import coil3.toBitmap
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import zerolink.core.Badge
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException
import kotlin.math.max

/** Pictures for the device's 320x170 screen. They are drawn here because the phone has fonts for every script. */
object Pictures {
    private const val W = 320
    private const val H = 170

    class Style(val top: Int, val bottom: Int, val accent: Int)

    val styles = listOf(
        Style(0xFF0C1210.toInt(), 0xFF0F3322.toInt(), 0xFF20E47C.toInt()),
        Style(0xFF0B1020.toInt(), 0xFF14305C.toInt(), 0xFF3FD5E8.toInt()),
        Style(0xFF140E22.toInt(), 0xFF3B2470.toInt(), 0xFFB79CFF.toInt()),
        Style(0xFF1A1208.toInt(), 0xFF5A3208.toInt(), 0xFFFFB547.toInt()),
        Style(0xFF1C0B0E.toInt(), 0xFF5F1A26.toInt(), 0xFFFF7B8A.toInt()),
    )

    private fun prefs(c: Context) = c.getSharedPreferences("badge", Context.MODE_PRIVATE)
    private fun photoFile(c: Context) = File(c.filesDir, "badge_photo.jpg")
    fun thumb(c: Context, device: String, id: String) = File(c.filesDir, "album/$device/$id.jpg")

    fun badge(c: Context) = prefs(c).run { Badge(getString("name", "").orEmpty(), getString("title", "").orEmpty(), getString("bio", "").orEmpty()) }
    fun style(c: Context) = prefs(c).getInt("style", 0).coerceIn(styles.indices)
    fun keep(c: Context, b: Badge, style: Int) = prefs(c).edit {
        putString("name", b.name)
        putString("title", b.title)
        putString("bio", b.bio)
        putInt("style", style)
    }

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

    suspend fun setPhoto(c: Context, uri: Uri) = withContext(Dispatchers.IO) {
        photoFile(c).writeBytes(jpeg(fill(load(c, uri, 800), 400, 400)))
    }

    suspend fun forScreen(c: Context, uri: Uri): ByteArray = withContext(Dispatchers.IO) { jpeg(fill(load(c, uri, 960), W, H)) }

    fun drawBadge(c: Context, b: Badge, style: Int): Bitmap {
        val st = styles[style]
        val out = createBitmap(W, H)
        val g = Canvas(out)
        val p = Paint(Paint.ANTI_ALIAS_FLAG or Paint.FILTER_BITMAP_FLAG)
        p.shader = LinearGradient(0f, 0f, W.toFloat(), H.toFloat(), st.top, st.bottom, Shader.TileMode.CLAMP)
        g.drawRect(0f, 0f, W.toFloat(), H.toFloat(), p)
        p.shader = null
        p.color = st.accent
        g.drawRect(0f, 0f, 5f, H.toFloat(), p)

        val photo = photoFile(c).takeIf { it.exists() }?.let { android.graphics.BitmapFactory.decodeFile(it.path) }
        var x = 20f
        if (photo != null) {
            val box = RectF(20f, 30f, 130f, 140f)
            p.shader = BitmapShader(photo, Shader.TileMode.CLAMP, Shader.TileMode.CLAMP).apply {
                setLocalMatrix(Matrix().apply { setRectToRect(RectF(0f, 0f, photo.width.toFloat(), photo.height.toFloat()), box, Matrix.ScaleToFit.FILL) })
            }
            g.drawRoundRect(box, 18f, 18f, p)
            p.shader = null
            p.style = Paint.Style.STROKE
            p.strokeWidth = 3f
            g.drawRoundRect(box, 18f, 18f, p)
            p.style = Paint.Style.FILL
            x = 146f
        }
        val width = (W - x - 14f).toInt()
        val bold = ResourcesCompat.getFont(c, R.font.inter_bold) ?: Typeface.DEFAULT_BOLD
        val medium = ResourcesCompat.getFont(c, R.font.inter_medium) ?: Typeface.DEFAULT
        val parts = listOfNotNull(
            text(b.name.ifBlank { c.getString(R.string.badge_name) }, bold, if (photo == null) 30f else 24f, 0xFFFFFFFF.toInt(), width, 2),
            b.title.takeIf { it.isNotBlank() }?.let { text(it, medium, 15f, st.accent, width, 2) },
            b.bio.takeIf { it.isNotBlank() }?.let { text(it, medium, 12f, 0xFFC9D1CC.toInt(), width, 3) },
        )
        var y = (H - parts.sumOf { it.height } - 6f * (parts.size - 1)) / 2
        for (l in parts) {
            g.save()
            g.translate(x, y)
            l.draw(g)
            g.restore()
            y += l.height + 6f
        }
        return out
    }

    private fun text(s: String, face: Typeface, size: Float, color: Int, width: Int, lines: Int): StaticLayout {
        val p = TextPaint(Paint.ANTI_ALIAS_FLAG).apply {
            typeface = face
            textSize = size
            this.color = color
        }
        return StaticLayout.Builder.obtain(s, 0, s.length, p, width)
            .setAlignment(Layout.Alignment.ALIGN_NORMAL)
            .setTextDirection(TextDirectionHeuristics.FIRSTSTRONG_LTR)
            .setMaxLines(lines)
            .setEllipsize(TextUtils.TruncateAt.END)
            .setIncludePad(false)
            .build()
    }
}
