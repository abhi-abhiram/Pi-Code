package dev.lean.term

import android.content.ClipData
import android.content.ClipboardManager
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.graphics.Typeface
import android.view.GestureDetector
import android.view.HapticFeedbackConstants
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.ScaleGestureDetector
import android.view.View
import android.view.inputmethod.BaseInputConnection
import android.view.inputmethod.EditorInfo
import android.view.inputmethod.InputConnection
import android.view.inputmethod.InputMethodManager
import android.widget.OverScroller
import android.widget.Toast

/** Draws the grid and turns touches and keys into bytes. */
class TermView(ctx: Context, private val conf: Config) : View(ctx) {
    interface Host {
        fun onGrid(rows: Int, cols: Int)  // the grid size is known or has changed
        fun onDeadKey()                   // a key was pressed after the shell ended
        fun onSticky()                    // Ctrl or Alt was switched on or off
    }

    var host: Host? = null
    var session: Session? = null
        set(s) {
            field = s
            offset = 0
            selecting = false
            hasSel = false
            fit()
            invalidate()
        }
    var ctrl = false
    var alt = false

    private val density = resources.displayMetrics.scaledDensity
    private val pad = 4 * resources.displayMetrics.density
    private val paint = Paint(Paint.ANTI_ALIAS_FLAG or Paint.SUBPIXEL_TEXT_FLAG)
    private var cw = 1f
    private var ch = 1f
    private var base = 0f
    private var size = 0f

    private var snap = IntArray(8)
    private var rows = 0
    private var cols = 0
    private var offset = 0      // lines scrolled back
    private var lastTop = 0
    private var scrollRest = 0f
    private val scroller = OverScroller(ctx)

    private var selecting = false
    private var hasSel = false
    private var ar = 0; private var ac = 0  // where the selection started (inclusive word)
    private var ae = 0
    private var r0 = 0; private var c0 = 0; private var r1 = 0; private var c1 = 0

    private val run = CharArray(512)
    private val one = CharArray(4)

    init {
        isFocusable = true
        isFocusableInTouchMode = true
        paint.typeface = Typeface.MONOSPACE
        setFont(conf.font)
    }

    // ---------- size ----------
    fun setFont(sp: Float) {
        size = Config.clampFont(sp)
        paint.textSize = size * density
        cw = paint.measureText("MMMMMMMMMM") / 10
        val m = paint.fontMetrics
        ch = Math.ceil((m.descent - m.ascent).toDouble()).toFloat()
        base = -m.ascent
        measureGrid()
        invalidate()
    }

    fun reload() {
        if (size != conf.font) setFont(conf.font)
        invalidate()
    }

    override fun onSizeChanged(w: Int, h: Int, ow: Int, oh: Int) = measureGrid()

    private fun measureGrid() {
        if (width == 0 || height == 0) return
        val c = Math.max(2, ((width - 2 * pad) / cw).toInt())
        val r = Math.max(1, (height / ch).toInt())
        if (r == rows && c == cols) return
        rows = r
        cols = c
        host?.onGrid(r, c)
        fit()
    }

    private fun fit() {
        val s = session ?: return
        if (rows == 0) return
        s.resize(rows, cols)
        if (snap.size != 8 + rows * cols * 5) snap = IntArray(8 + rows * cols * 5)
        hasSel = false
        lastTop = 0
    }

    // ---------- drawing ----------
    override fun onDraw(g: Canvas) {
        g.drawColor(conf.bg)
        val s = session ?: return
        if (snap.size == 8) return
        s.snapshot(offset, snap)
        if (offset > 0 && lastTop != 0 && snap[3] != lastTop) {  // stay on the same text while output arrives
            offset = Math.max(0, offset + snap[3] - lastTop)
            s.snapshot(offset, snap)
        }
        lastTop = snap[3]
        offset = snap[6]
        for (y in 0 until rows) drawRow(g, y)
        if (s.alive) drawCursor(g)
    }

    private fun at(y: Int, x: Int) = 8 + (y * cols + x) * 5

    private fun selected(y: Int, x: Int): Boolean {
        if (!hasSel) return false
        val r = snap[3] - snap[6] + y
        return (r > r0 || r == r0 && x >= c0) && (r < r1 || r == r1 && x <= c1)
    }

    private fun drawRow(g: Canvas, y: Int) {
        val top = y * ch
        var x = 0
        while (x < cols) {  // backgrounds
            val bg = if (selected(y, x)) conf.select else snap[at(y, x) + 3]
            var e = x + 1
            while (e < cols && (if (selected(y, e)) conf.select else snap[at(y, e) + 3]) == bg) e++
            if (bg != conf.bg) {
                paint.color = bg
                g.drawRect(pad + x * cw, top, pad + e * cw, top + ch, paint)
            }
            x = e
        }
        x = 0
        while (x < cols) {  // text, in runs that share a style
            val i = at(y, x)
            val cp = snap[i]
            if (cp == 0 && snap[i + 4] and LINES == 0) { x++; continue }
            if (cp in 0x20..0x7e && snap[i + 1] == 0) {
                var n = 0
                while (x + n < cols && n < run.size) {
                    val j = at(y, x + n)
                    val c = snap[j]
                    if (c !in 0x20..0x7e || snap[j + 1] != 0 || snap[j + 2] != snap[i + 2] || snap[j + 4] != snap[i + 4]) break
                    run[n++] = c.toChar()
                }
                style(snap[i + 2], snap[i + 4])
                g.drawText(run, 0, n, pad + x * cw, top + base, paint)
                lines(g, x, top, n, snap[i + 4])
                x += n
            } else {
                glyph(g, i, x, top, snap[i + 2])
                x++
            }
        }
        plain()
    }

    private fun style(fg: Int, a: Int) {
        paint.color = fg
        paint.isFakeBoldText = a and BOLD != 0
        paint.textSkewX = if (a and ITALIC != 0) -0.2f else 0f
    }

    private fun plain() {
        paint.isFakeBoldText = false
        paint.textSkewX = 0f
    }

    private fun lines(g: Canvas, x: Int, top: Float, n: Int, a: Int) {
        val t = Math.max(1f, ch / 16)
        if (a and UNDER != 0) g.drawRect(pad + x * cw, top + base + t, pad + (x + n) * cw, top + base + 2 * t, paint)
        if (a and STRIKE != 0) g.drawRect(pad + x * cw, top + base * 0.68f, pad + (x + n) * cw, top + base * 0.68f + t, paint)
    }

    /** One cell that isn't plain ASCII. */
    private fun glyph(g: Canvas, i: Int, x: Int, top: Float, fg: Int) {
        val cp = snap[i]
        val a = snap[i + 4]
        val w = Math.max(1, a shr 8)
        style(fg, a)
        if (cp != 0 && !box(g, cp, pad + x * cw, top)) {
            var n = Character.toChars(cp, one, 0)
            if (snap[i + 1] in 1..0xffff) one[n++] = snap[i + 1].toChar()
            val need = paint.measureText(one, 0, n)
            if (need > w * cw * 1.02f) paint.textScaleX = w * cw / need
            g.drawText(one, 0, n, pad + x * cw, top + base, paint)
            paint.textScaleX = 1f
        }
        lines(g, x, top, w, a)
    }

    /** Lines and blocks are drawn by hand so that neighbouring cells join up. */
    private fun box(g: Canvas, cp: Int, x: Float, y: Float): Boolean {
        if (cp in 0x2580..0x2588) {
            if (cp == 0x2580) g.drawRect(x, y, x + cw, y + ch / 2, paint)
            else g.drawRect(x, y + ch * (0x2588 - cp) / 8, x + cw, y + ch, paint)
            return true
        }
        val k = BOX.indexOf(cp.toChar())
        if (cp !in 0x2500..0x257f || k < 0) return false
        val m = ARMS[k].toInt() - 48  // bits: up 1, down 2, left 4, right 8
        val t = Math.max(1f, Math.round(ch / 14).toFloat())
        val cx = Math.round(x + (cw - t) / 2).toFloat()
        val cy = Math.round(y + (ch - t) / 2).toFloat()
        if (m and 1 != 0) g.drawRect(cx, y, cx + t, cy + t, paint)
        if (m and 2 != 0) g.drawRect(cx, cy, cx + t, y + ch, paint)
        if (m and 4 != 0) g.drawRect(x, cy, cx + t, cy + t, paint)
        if (m and 8 != 0) g.drawRect(cx, cy, x + cw, cy + t, paint)
        return true
    }

    private fun drawCursor(g: Canvas) {
        val y = snap[1]
        val x = snap[0]
        if (y < 0) return
        val i = at(y, x)
        val w = Math.max(1, snap[i + 4] shr 8) * cw
        val l = pad + x * cw
        val t = y * ch
        val thin = Math.max(2f, ch / 10)
        paint.color = conf.cursor
        when (snap[5]) {
            3, 4 -> g.drawRect(l, t + ch - thin, l + w, t + ch, paint)
            5, 6 -> g.drawRect(l, t, l + thin, t + ch, paint)
            else -> {
                g.drawRect(l, t, l + w, t + ch, paint)
                if (snap[i] > 0x20) glyph(g, i, x, t, conf.bg)
                plain()
            }
        }
    }

    // ---------- touch ----------
    private val scale = ScaleGestureDetector(ctx, object : ScaleGestureDetector.SimpleOnScaleGestureListener() {
        override fun onScale(d: ScaleGestureDetector): Boolean {
            val want = Config.clampFont(size * d.scaleFactor)
            if (Math.abs(want - size) < 0.4f) return false  // keep accumulating
            setFont(want)
            return true
        }

        override fun onScaleEnd(d: ScaleGestureDetector) = conf.saveFont(size)
    })

    private val gesture = GestureDetector(ctx, object : GestureDetector.SimpleOnGestureListener() {
        override fun onDown(e: MotionEvent): Boolean {
            scroller.forceFinished(true)
            scrollRest = 0f
            return true
        }

        override fun onSingleTapUp(e: MotionEvent): Boolean {
            if (hasSel) { hasSel = false; invalidate(); return true }
            if (snap[4] and MOUSE != 0 && offset == 0) mouse(0, e, true)
            showKeyboard()
            return true
        }

        override fun onScroll(a: MotionEvent?, b: MotionEvent, dx: Float, dy: Float): Boolean {
            scrollRest += dy
            val n = (scrollRest / ch).toInt()
            if (n != 0) { scrollRest -= n * ch; scrollLines(-n, b) }
            return true
        }

        override fun onFling(a: MotionEvent?, b: MotionEvent, vx: Float, vy: Float): Boolean {
            if (snap[4] and (MOUSE or ALT) == 0) {
                scroller.fling(0, (offset * ch).toInt(), 0, vy.toInt(), 0, 0, 0, (snap[2] * ch).toInt())
                postInvalidateOnAnimation()
            }
            return true
        }

        override fun onLongPress(e: MotionEvent) {
            if (scale.isInProgress || snap.size == 8) return
            performHapticFeedback(HapticFeedbackConstants.LONG_PRESS)
            selecting = true
            hasSel = true
            val y = row(e)
            var a = col(e)
            var b = a
            while (a > 0 && word(y, a - 1)) a--
            while (b < cols - 1 && word(y, b + 1)) b++
            ar = snap[3] - snap[6] + y
            ac = a
            ae = b
            extend(e)
        }
    })

    private fun row(e: MotionEvent) = Math.max(0, Math.min(rows - 1, (e.y / ch).toInt()))
    private fun col(e: MotionEvent) = Math.max(0, Math.min(cols - 1, ((e.x - pad) / cw).toInt()))
    private fun word(y: Int, x: Int) = snap[at(y, x)] > 0x20 || snap[at(y, x) + 4] shr 8 == 0

    private fun extend(e: MotionEvent) {
        val r = snap[3] - snap[6] + row(e)
        val c = col(e)
        if (r < ar || r == ar && c < ac) { r0 = r; c0 = c; r1 = ar; c1 = ae }
        else { r0 = ar; c0 = ac; r1 = r; c1 = if (r == ar) Math.max(c, ae) else c }
        invalidate()
    }

    override fun onTouchEvent(e: MotionEvent): Boolean {
        if (selecting) {
            when (e.actionMasked) {
                MotionEvent.ACTION_MOVE -> extend(e)
                MotionEvent.ACTION_CANCEL -> { selecting = false; hasSel = false; invalidate() }
                MotionEvent.ACTION_UP -> { selecting = false; copy() }
            }
            return true
        }
        scale.onTouchEvent(e)
        if (!scale.isInProgress) gesture.onTouchEvent(e)
        return true
    }

    /** Positive n goes back in time. */
    private fun scrollLines(n: Int, e: MotionEvent) {
        val mode = snap[4]
        if (mode and MOUSE != 0) {
            for (i in 0 until Math.abs(n)) mouse(if (n > 0) 64 else 65, e, false)
        } else if (mode and ALT != 0) {
            for (i in 0 until Math.abs(n)) session?.write(arrow(if (n > 0) 'A' else 'B', 0))
        } else {
            offset = Math.max(0, Math.min(snap[2], offset + n))
            invalidate()
        }
    }

    override fun computeScroll() {
        if (!scroller.computeScrollOffset()) return
        offset = Math.max(0, (scroller.currY / ch).toInt())
        postInvalidateOnAnimation()
    }

    private fun mouse(button: Int, e: MotionEvent, release: Boolean) {
        val x = col(e) + 1
        val y = row(e) + 1
        if (snap[4] and SGR != 0) {
            session?.write("\u001b[<$button;$x;${y}M")
            if (release) session?.write("\u001b[<$button;$x;${y}m")
        } else if (x < 223 && y < 223) {
            session?.write(byteArrayOf(27, 91, 77, (32 + button).toByte(), (32 + x).toByte(), (32 + y).toByte()))
            if (release) session?.write(byteArrayOf(27, 91, 77, 35, (32 + x).toByte(), (32 + y).toByte()))
        }
    }

    // ---------- clipboard ----------
    private fun clip() = context.getSystemService(Context.CLIPBOARD_SERVICE) as ClipboardManager

    private fun copy() {
        val s = session?.text(r0, c0, r1, c1) ?: ""
        if (s.isEmpty()) { hasSel = false; invalidate(); return }
        clip().setPrimaryClip(ClipData.newPlainText("terminal", s))
        Toast.makeText(context, "Copied", Toast.LENGTH_SHORT).show()
    }

    fun paste() {
        val c = clip().primaryClip ?: return
        if (c.itemCount == 0) return
        // An escape inside pasted text could end bracketed paste early, so it is removed.
        val s = c.getItemAt(0).coerceToText(context).toString()
            .replace("\u001b", "").replace("\r\n", "\r").replace('\n', '\r')
        send(if (snap[4] and PASTE != 0) "\u001b[200~$s\u001b[201~" else s)
    }

    // ---------- keyboard ----------
    fun showKeyboard() {
        requestFocus()
        (context.getSystemService(Context.INPUT_METHOD_SERVICE) as InputMethodManager).showSoftInput(this, 0)
    }

    private fun send(s: String) = send(s.toByteArray())

    private fun send(b: ByteArray) {
        val s = session ?: return
        if (!s.alive) { host?.onDeadKey(); return }
        if (offset != 0 || hasSel) {
            offset = 0
            hasSel = false
            scroller.forceFinished(true)
            invalidate()
        }
        s.write(b)
    }

    /** Typed text, with Ctrl and Alt from the key row applied to its first character. */
    fun type(text: String, c: Boolean = false, a: Boolean = false) {
        if (text.isEmpty()) return
        val withCtrl = c || ctrl
        val withAlt = a || alt
        var s = text.replace('\n', '\r')
        if (withCtrl) s = control(s[0]).toString() + s.substring(1)
        if (withAlt) s = "\u001b$s"
        release()
        send(s)
    }

    private fun release() {
        if (!ctrl && !alt) return
        ctrl = false
        alt = false
        host?.onSticky()
    }

    private fun control(c: Char): Char = when (c) {
        in 'a'..'z', in '@'..'_' -> (c.toInt() and 31).toChar()
        ' ' -> 0.toChar()
        '?' -> 127.toChar()
        '/' -> 31.toChar()
        else -> c
    }

    private fun arrow(k: Char, mods: Int) =
        if (mods != 0) "\u001b[1;${mods + 1}$k" else if (snap[4] and APPCUR != 0) "\u001bO$k" else "\u001b[$k"

    /** Returns false for keys we don't handle. mods: shift 1, alt 2, ctrl 4. */
    fun key(code: Int, mods: Int = 0): Boolean {
        val m = mods or (if (alt) 2 else 0) or (if (ctrl) 4 else 0)
        val tail = if (m != 0) ";${m + 1}~" else "~"
        val s = when (code) {
            KeyEvent.KEYCODE_DPAD_UP -> arrow('A', m)
            KeyEvent.KEYCODE_DPAD_DOWN -> arrow('B', m)
            KeyEvent.KEYCODE_DPAD_RIGHT -> arrow('C', m)
            KeyEvent.KEYCODE_DPAD_LEFT -> arrow('D', m)
            KeyEvent.KEYCODE_MOVE_HOME -> arrow('H', m)
            KeyEvent.KEYCODE_MOVE_END -> arrow('F', m)
            KeyEvent.KEYCODE_ENTER, KeyEvent.KEYCODE_NUMPAD_ENTER -> if (m and 2 != 0) "\u001b\r" else "\r"
            KeyEvent.KEYCODE_DEL -> if (m and 2 != 0) "\u001b\u007f" else if (m and 4 != 0) "\u0017" else "\u007f"
            KeyEvent.KEYCODE_TAB -> if (m and 1 != 0) "\u001b[Z" else "\t"
            KeyEvent.KEYCODE_ESCAPE -> "\u001b"
            KeyEvent.KEYCODE_INSERT -> "\u001b[2$tail"
            KeyEvent.KEYCODE_FORWARD_DEL -> "\u001b[3$tail"
            KeyEvent.KEYCODE_PAGE_UP -> "\u001b[5$tail"
            KeyEvent.KEYCODE_PAGE_DOWN -> "\u001b[6$tail"
            in KeyEvent.KEYCODE_F1..KeyEvent.KEYCODE_F4 ->
                if (m != 0) "\u001b[1;${m + 1}${'P' + (code - KeyEvent.KEYCODE_F1)}" else "\u001bO${'P' + (code - KeyEvent.KEYCODE_F1)}"
            in KeyEvent.KEYCODE_F5..KeyEvent.KEYCODE_F12 -> "\u001b[${FKEYS[code - KeyEvent.KEYCODE_F5]}$tail"
            else -> return false
        }
        release()
        send(s)
        return true
    }

    override fun onKeyDown(code: Int, e: KeyEvent): Boolean {
        if (e.isSystem) return super.onKeyDown(code, e)
        val mods = (if (e.isShiftPressed) 1 else 0) or (if (e.isAltPressed) 2 else 0) or (if (e.isCtrlPressed) 4 else 0)
        if (key(code, mods)) return true
        val drop = KeyEvent.META_CTRL_MASK or KeyEvent.META_ALT_LEFT_ON or
            (if (e.metaState and KeyEvent.META_ALT_RIGHT_ON == 0) KeyEvent.META_ALT_ON else 0)
        val c = e.getUnicodeChar(e.metaState and drop.inv())
        if (c <= 0) return super.onKeyDown(code, e)  // modifiers and dead accents
        type(String(Character.toChars(c)), e.isCtrlPressed, e.metaState and KeyEvent.META_ALT_LEFT_ON != 0)
        return true
    }

    override fun onCheckIsTextEditor() = true

    override fun onCreateInputConnection(o: EditorInfo): InputConnection {
        o.inputType = EditorInfo.TYPE_CLASS_TEXT or EditorInfo.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD or
            EditorInfo.TYPE_TEXT_FLAG_NO_SUGGESTIONS
        o.imeOptions = EditorInfo.IME_FLAG_NO_FULLSCREEN or EditorInfo.IME_FLAG_NO_EXTRACT_UI or EditorInfo.IME_ACTION_NONE
        return Input()
    }

    /** Text goes to the shell as it is typed; if the keyboard revises a word, we backspace and retype. */
    private inner class Input : BaseInputConnection(this, false) {
        private var word = ""

        private fun revise(s: String) {
            var same = 0
            while (same < s.length && same < word.length && s[same] == word[same]) same++
            if (same > 0 && Character.isHighSurrogate(s[same - 1])) same--
            val gone = word.codePointCount(same, word.length)
            if (gone > 0) send(ByteArray(gone) { 127 })
            type(s.substring(same))
        }

        override fun setComposingText(t: CharSequence, pos: Int): Boolean {
            val s = t.toString()
            revise(s)
            word = s
            return true
        }

        override fun commitText(t: CharSequence, pos: Int): Boolean {
            revise(t.toString())
            word = ""
            return true
        }

        override fun finishComposingText(): Boolean { word = ""; return true }

        override fun deleteSurroundingText(before: Int, after: Int): Boolean {
            word = ""
            if (before > 0) send(ByteArray(Math.min(before, 256)) { 127 })
            return true
        }
    }

    private companion object {
        const val BOLD = 1
        const val ITALIC = 4
        const val UNDER = 8
        const val STRIKE = 64
        const val LINES = UNDER or STRIKE

        const val APPCUR = 1
        const val PASTE = 2
        const val MOUSE = 4
        const val SGR = 8
        const val ALT = 16

        val FKEYS = intArrayOf(15, 17, 18, 19, 20, 21, 23, 24)
        const val BOX = "\u2500\u2502\u250c\u2510\u2514\u2518\u251c\u2524\u252c\u2534\u253c\u256d\u256e\u256f\u2570"
        const val ARMS = "\u003c\u0033\u003a\u0036\u0039\u0035\u003b\u0037\u003e\u003d\u003f\u003a\u0036\u0035\u0039"
    }
}
