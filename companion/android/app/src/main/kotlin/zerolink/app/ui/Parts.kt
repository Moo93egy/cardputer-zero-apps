package zerolink.app.ui

import androidx.annotation.DrawableRes
import androidx.compose.foundation.BorderStroke
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.LocalIndication
import androidx.compose.foundation.clickable
import androidx.compose.foundation.indication
import androidx.compose.foundation.interaction.MutableInteractionSource
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.ColumnScope
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.RowScope
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.asPaddingValues
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.LazyListScope
import androidx.compose.foundation.shape.CircleShape
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.Icon
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.OutlinedTextFieldDefaults
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.runtime.remember
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.alpha
import androidx.compose.ui.draw.clip
import androidx.compose.ui.draw.scale
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalLayoutDirection
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.heading
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.VisualTransformation
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.text.style.TextOverflow
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.LayoutDirection
import androidx.compose.ui.unit.TextUnit
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import zerolink.app.R

val CardShape = RoundedCornerShape(14.dp)

@Composable
fun T(
    text: String, modifier: Modifier = Modifier, size: TextUnit = 14.sp, color: Color = c.text, weight: FontWeight = FontWeight.Normal,
    lines: Int = Int.MAX_VALUE, align: TextAlign? = null,
) = Text(
    text, modifier, color = color, fontSize = size, fontWeight = weight, maxLines = lines, overflow = TextOverflow.Ellipsis,
    lineHeight = size * 1.38f, textAlign = align, fontFamily = Inter,
)

@Composable
fun Ic(@DrawableRes icon: Int, tint: Color = c.text, size: Dp = 20.dp, modifier: Modifier = Modifier, label: String? = null) =
    Icon(painterResource(icon), label, modifier.size(size), tint)

/** Arrows point the other way in right-to-left languages. */
@Composable
fun Chevron(back: Boolean = false, tint: Color = c.faint, size: Dp = 18.dp, label: String? = null) = Ic(
    if (back) R.drawable.ic_chevron_left else R.drawable.ic_chevron_right, tint, size,
    Modifier.scale(if (LocalLayoutDirection.current == LayoutDirection.Rtl) -1f else 1f, 1f), label,
)

@Composable
fun Panel(
    modifier: Modifier = Modifier, back: Color = c.card, line: Color = c.line, pad: Dp = 14.dp, onClick: (() -> Unit)? = null,
    content: @Composable ColumnScope.() -> Unit,
) = Column(
    modifier.clip(CardShape).background(back).border(1.dp, line, CardShape)
        .then(if (onClick != null) Modifier.clickable(onClick = onClick) else Modifier).padding(pad),
    content = content,
)

enum class PillStyle { Solid, Tint, Outline, Grey }

/** With [reach] it can also be hit a bit beside it, for small ones on something that can be tapped too. */
@Composable
fun Pill(
    text: String, modifier: Modifier = Modifier, @DrawableRes icon: Int? = null, style: PillStyle = PillStyle.Outline, big: Boolean = false,
    enabled: Boolean = true, busy: Boolean = false, reach: Boolean = false, onClick: () -> Unit,
) {
    val fore = when (style) {
        PillStyle.Solid -> c.onGreen
        PillStyle.Tint, PillStyle.Outline -> c.green
        PillStyle.Grey -> c.text
    }
    val back = when (style) {
        PillStyle.Solid -> c.green
        PillStyle.Tint -> c.tint
        PillStyle.Outline -> c.card
        PillStyle.Grey -> c.raised
    }
    val touch = remember { MutableInteractionSource() }
    val click = Modifier.clickable(touch, if (reach) null else LocalIndication.current, enabled, role = Role.Button) { if (!busy) onClick() }
    Row(
        (if (reach) modifier.then(click).padding(horizontal = 6.dp, vertical = 9.dp) else modifier)
            .heightIn(min = if (big) 48.dp else 34.dp).clip(CircleShape).background(back)
            .then(if (style == PillStyle.Outline) Modifier.border(BorderStroke(1.dp, c.tintLine), CircleShape) else Modifier)
            .then(if (reach) Modifier.indication(touch, LocalIndication.current) else click)
            .alpha(if (enabled) 1f else 0.45f)
            .padding(horizontal = if (big) 20.dp else 13.dp, vertical = 6.dp),
        horizontalArrangement = Arrangement.spacedBy(7.dp, Alignment.CenterHorizontally),
        verticalAlignment = Alignment.CenterVertically,
    ) {
        if (busy) CircularProgressIndicator(Modifier.size(16.dp), fore, 2.dp) else if (icon != null) Ic(icon, fore, if (big) 19.dp else 15.dp)
        T(text, size = if (big) 15.sp else 13.sp, color = fore, weight = FontWeight.SemiBold, lines = 1)
    }
}

/** A coloured square with an icon. */
@Composable
fun IconTile(@DrawableRes icon: Int, color: Color, size: Dp = 38.dp) = Box(
    Modifier.size(size).clip(RoundedCornerShape(size / 3.6f)).background(color.copy(alpha = if (c.dark) 0.16f else 0.12f)),
    Alignment.Center,
) { Ic(icon, color, size * 0.52f) }

@Composable
fun Tag(text: String, color: Color = c.green, modifier: Modifier = Modifier) = T(
    text, modifier.clip(RoundedCornerShape(6.dp)).background(color.copy(alpha = 0.16f)).padding(horizontal = 7.dp, vertical = 2.dp),
    size = 11.sp, color = color, weight = FontWeight.SemiBold, lines = 1,
)

@Composable
fun BigTitle(text: String, badge: String? = null, action: @Composable RowScope.() -> Unit = {}) = Row(
    Modifier.fillMaxWidth().padding(top = 10.dp, bottom = 2.dp),
    verticalAlignment = Alignment.CenterVertically,
) {
    Row(Modifier.weight(1f), verticalAlignment = Alignment.CenterVertically) {
        T(text, Modifier.weight(1f, fill = false).semantics { heading() }, size = 28.sp, weight = FontWeight.Bold, lines = 1)
        if (badge != null) {
            Spacer(Modifier.width(9.dp))
            T(badge, Modifier.border(1.dp, c.tintLine, CircleShape).padding(horizontal = 8.dp, vertical = 1.dp), 12.sp, c.green, FontWeight.SemiBold)
        }
    }
    action()
}

@Composable
fun Section(text: String, link: String? = null, onLink: () -> Unit = {}) = Row(
    Modifier.fillMaxWidth().padding(top = 8.dp), verticalAlignment = Alignment.CenterVertically,
) {
    T(text, Modifier.weight(1f).semantics { heading() }, size = 17.sp, weight = FontWeight.Bold)
    if (link != null) {
        Row(Modifier.clip(CircleShape).clickable(onClick = onLink).padding(6.dp), verticalAlignment = Alignment.CenterVertically) {
            T(link, size = 13.sp, color = c.green, weight = FontWeight.Medium)
            Chevron(tint = c.green, size = 15.dp)
        }
    }
}

/** One line of a grouped list. */
@Composable
fun Line(
    @DrawableRes icon: Int, color: Color, title: String, sub: String? = null, value: String? = null, first: Boolean = false,
    end: (@Composable () -> Unit)? = null, onClick: (() -> Unit)? = null,
) {
    if (!first) Box(Modifier.fillMaxWidth().padding(start = 62.dp).heightIn(min = 1.dp).background(c.line.copy(alpha = 0.6f)))
    Row(
        Modifier.fillMaxWidth().then(if (onClick != null) Modifier.clickable(onClick = onClick) else Modifier).padding(horizontal = 14.dp, vertical = 11.dp),
        Arrangement.spacedBy(12.dp), Alignment.CenterVertically,
    ) {
        IconTile(icon, color, 36.dp)
        Column(Modifier.weight(1f)) {
            T(title, size = 15.sp, weight = FontWeight.Medium, lines = 2)
            if (!sub.isNullOrEmpty()) T(sub, size = 12.sp, color = c.dim, lines = 2)
        }
        if (value != null) T(value, size = 13.sp, color = c.dim, lines = 1)
        if (end != null) end() else if (onClick != null) Chevron()
    }
}

@Composable
fun Strip(text: String, action: String? = null, onClick: () -> Unit = {}) = Row(
    Modifier.fillMaxWidth().clip(CardShape).background(c.amber.copy(alpha = 0.13f)).border(1.dp, c.amber.copy(alpha = 0.35f), CardShape)
        .clickable(enabled = action != null, onClick = onClick).padding(horizontal = 13.dp, vertical = 10.dp),
    Arrangement.spacedBy(10.dp), Alignment.CenterVertically,
) {
    Ic(R.drawable.ic_triangle_alert, c.amber, 18.dp)
    T(text, Modifier.weight(1f), 13.sp, c.text)
    if (action != null) T(action, size = 13.sp, color = c.amber, weight = FontWeight.SemiBold)
}

@Composable
fun Field(
    value: String, onChange: (String) -> Unit, label: String, modifier: Modifier = Modifier, single: Boolean = true,
    transform: VisualTransformation = VisualTransformation.None,
    keyboard: androidx.compose.foundation.text.KeyboardOptions = androidx.compose.foundation.text.KeyboardOptions.Default,
    error: String? = null, trailing: @Composable (() -> Unit)? = null,
) = OutlinedTextField(
    value, onChange, modifier.fillMaxWidth(), label = { Text(label) }, singleLine = single, visualTransformation = transform,
    keyboardOptions = keyboard, isError = error != null, supportingText = error?.let { { Text(it) } }, trailingIcon = trailing,
    shape = CardShape,
    colors = OutlinedTextFieldDefaults.colors(
        focusedBorderColor = c.green, unfocusedBorderColor = c.line, focusedLabelColor = c.green, cursorColor = c.green,
        unfocusedContainerColor = c.card, focusedContainerColor = c.card,
    ),
)

@Composable
fun Empty(@DrawableRes icon: Int, title: String, text: String, action: @Composable () -> Unit = {}) = Column(
    Modifier.fillMaxWidth().padding(vertical = 44.dp, horizontal = 24.dp), Arrangement.spacedBy(10.dp), Alignment.CenterHorizontally,
) {
    IconTile(icon, c.green, 60.dp)
    T(title, size = 17.sp, weight = FontWeight.Bold, align = TextAlign.Center)
    T(text, size = 14.sp, color = c.dim, align = TextAlign.Center)
    action()
}

@Composable
fun Wait() = Box(Modifier.fillMaxWidth().padding(40.dp), Alignment.Center) { CircularProgressIndicator(color = c.green, strokeWidth = 3.dp) }

@Composable
fun pagePadding(bottom: Dp): PaddingValues {
    val s = WindowInsets.safeDrawing.asPaddingValues()
    val d = LocalLayoutDirection.current
    return PaddingValues(s.calculateLeftPadding(d) + 16.dp, s.calculateTopPadding(), s.calculateRightPadding(d) + 16.dp, s.calculateBottomPadding() + bottom)
}

/** A page below the tabs, with a back arrow. */
@Composable
fun Page(title: String, onBack: () -> Unit, action: @Composable RowScope.() -> Unit = {}, content: LazyListScope.() -> Unit) = Column(
    Modifier.fillMaxSize().background(c.back),
) {
    val pad = pagePadding(24.dp)
    val d = LocalLayoutDirection.current
    Row(
        Modifier.fillMaxWidth().padding(start = 8.dp, end = 16.dp, top = pad.calculateTopPadding() + 6.dp, bottom = 6.dp),
        Arrangement.spacedBy(6.dp), Alignment.CenterVertically,
    ) {
        Box(Modifier.size(44.dp).clip(CircleShape).clickable(role = Role.Button, onClick = onBack), Alignment.Center) {
            Chevron(true, c.text, 24.dp, stringResource(R.string.back))
        }
        T(title, Modifier.weight(1f).semantics { heading() }, 19.sp, weight = FontWeight.Bold, lines = 1)
        action()
    }
    LazyColumn(
        Modifier.weight(1f).fillMaxWidth(),
        contentPadding = PaddingValues(pad.calculateLeftPadding(d), 6.dp, pad.calculateRightPadding(d), pad.calculateBottomPadding()),
        verticalArrangement = Arrangement.spacedBy(12.dp),
        content = content,
    )
}
