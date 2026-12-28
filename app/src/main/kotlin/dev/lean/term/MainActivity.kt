package dev.lean.term

import android.app.Activity
import android.graphics.Typeface
import android.os.Bundle
import android.os.FileObserver
import android.os.Handler
import android.view.Gravity
import android.view.HapticFeedbackConstants
import android.view.KeyEvent
import android.view.MotionEvent
import android.view.View
import android.view.ViewTreeObserver
import android.widget.LinearLayout
import android.widget.TextView
import java.io.File

class MainActivity : Activity(), TermView.Host {
    private lateinit var conf: Config
    private lateinit var term: TermView
    private lateinit var bar: LinearLayout
    private lateinit var watcher: FileObserver  // must be kept: a collected observer goes silent
    private val ui = Handler()
    private val redraw = Runnable { term.postInvalidateOnAnimation() }
    private var ctrlKey: TextView? = null
    private var altKey: TextView? = null
    private var builtKeys = ""

    override fun onCreate(state: Bundle?) {
        super.onCreate(state)
        val home = filesDir
        conf = Config(File(home, CONF))
        term = TermView(this, conf)
        term.host = this
        bar = LinearLayout(this)
        bar.visibility = View.GONE
        val root = LinearLayout(this)
        root.orientation = LinearLayout.VERTICAL
        root.addView(term, LinearLayout.LayoutParams(-1, 0, 1f))
        root.addView(bar, LinearLayout.LayoutParams(-1, dp(42)))
        setContentView(root)
        apply()

        watcher = object : FileObserver(home.path, CLOSE_WRITE or MOVED_TO) {
            override fun onEvent(event: Int, path: String?) {
                if (path == CONF) ui.post { conf.load(); apply() }
            }
        }
        watcher.startWatching()

        // The key row is only useful next to the on-screen keyboard.
        root.viewTreeObserver.addOnGlobalLayoutListener(ViewTreeObserver.OnGlobalLayoutListener {
            val insets = window.decorView.rootWindowInsets
            val want = if (insets != null && insets.systemWindowInsetBottom > dp(120)) View.VISIBLE else View.GONE
            if (bar.visibility != want) bar.visibility = want
        })
        term.requestFocus()
    }

    override fun onDestroy() {
        watcher.stopWatching()
        val s = session
        if (s != null && s.onChange === redraw) {  // a newer activity may already own it
            s.onChange = null
            s.onExit = null
        }
        super.onDestroy()
    }

    override fun onBackPressed() { moveTaskToBack(true) }  // keep the shell

    private fun dp(v: Int) = (v * resources.displayMetrics.density).toInt()

    /** Shows whatever lean.conf says now. */
    private fun apply() {
        Native.palette(conf.palette)
        window.decorView.setBackgroundColor(conf.bg)
        window.statusBarColor = conf.bg
        window.navigationBarColor = conf.bg
        bar.setBackgroundColor(conf.bar)
        val now = conf.keys + conf.barText
        if (now != builtKeys) { builtKeys = now; buildKeys() }
        term.reload()
    }

    // ---------- shell ----------
    override fun onGrid(rows: Int, cols: Int) {
        val s = session ?: Session(filesDir, cacheDir, commands(), applicationInfo.sourceDir, rows, cols).also { session = it }
        if (term.session === s) return
        s.onChange = redraw
        s.onExit = Runnable { ui.post { ended(s) } }
        term.session = s
        if (!s.alive) term.postInvalidate()
    }

    /** Puts our own shell commands on disk, fresh each time so that app updates reach them. */
    private fun commands(): File {
        val dir = File(filesDir.parentFile, "bin")
        try {
            dir.mkdirs()
            val f = File(dir, "setup-pi")
            f.writeBytes(assets.open("setup-pi").readBytes())
            f.setExecutable(true)
        } catch (e: java.io.IOException) { }  // storage full: the terminal itself still works
        return dir
    }

    private fun ended(s: Session) {
        if (s !== session) return
        term.invalidate()
        // A shell that dies at once has a problem worth reading; otherwise "exit" closes the app.
        if (System.nanoTime() - s.started < 1000000000L) return
        drop()
        finishAndRemoveTask()
    }

    private fun drop() {
        val old = session
        session = null
        term.session = null
        old?.free()
    }

    override fun onDeadKey() {
        val s = session ?: return
        drop()
        onGrid(s.rows, s.cols)
    }

    // ---------- key row ----------
    override fun onSticky() {
        paintSticky(ctrlKey, term.ctrl)
        paintSticky(altKey, term.alt)
    }

    private fun paintSticky(v: TextView?, on: Boolean) {
        v?.setTextColor(if (on) conf.bar else conf.barText)
        v?.setBackgroundColor(if (on) conf.barText else 0)
    }

    private fun buildKeys() {
        bar.removeAllViews()
        ctrlKey = null
        altKey = null
        for (name in conf.keys.split(' ')) {
            if (name.isEmpty()) continue
            val v = TextView(this)
            v.text = name
            v.gravity = Gravity.CENTER
            v.setTextColor(conf.barText)
            v.textSize = if (name.length > 1) 11f else 16f
            v.typeface = Typeface.DEFAULT_BOLD
            v.maxLines = 1
            when (name) {
                "CTRL" -> { ctrlKey = v; tap(v, false, Runnable { term.ctrl = !term.ctrl; onSticky() }) }
                "ALT" -> { altKey = v; tap(v, false, Runnable { term.alt = !term.alt; onSticky() }) }
                "PASTE" -> tap(v, false, Runnable { term.paste() })
                else -> {
                    val code = codeOf(name)
                    tap(v, true, Runnable { if (code != 0) term.key(code) else term.type(name) })
                }
            }
            bar.addView(v, LinearLayout.LayoutParams(0, -1, 1f))
        }
        onSticky()
    }

    private fun codeOf(name: String) = when (name) {
        "ESC" -> KeyEvent.KEYCODE_ESCAPE
        "TAB" -> KeyEvent.KEYCODE_TAB
        "\u2190" -> KeyEvent.KEYCODE_DPAD_LEFT
        "\u2193" -> KeyEvent.KEYCODE_DPAD_DOWN
        "\u2191" -> KeyEvent.KEYCODE_DPAD_UP
        "\u2192" -> KeyEvent.KEYCODE_DPAD_RIGHT
        "HOME" -> KeyEvent.KEYCODE_MOVE_HOME
        "END" -> KeyEvent.KEYCODE_MOVE_END
        "PGUP" -> KeyEvent.KEYCODE_PAGE_UP
        "PGDN" -> KeyEvent.KEYCODE_PAGE_DOWN
        else -> 0
    }

    /** Acts on touch down, and repeats while held if asked to. */
    private fun tap(v: View, repeat: Boolean, act: Runnable) {
        val again = object : Runnable {
            override fun run() { act.run(); ui.postDelayed(this, 50) }
        }
        v.setOnTouchListener(View.OnTouchListener { _, e ->
            when (e.actionMasked) {
                MotionEvent.ACTION_DOWN -> {
                    v.performHapticFeedback(HapticFeedbackConstants.KEYBOARD_TAP)
                    v.alpha = 0.5f
                    act.run()
                    if (repeat) ui.postDelayed(again, 400)
                }
                MotionEvent.ACTION_UP, MotionEvent.ACTION_CANCEL -> { v.alpha = 1f; ui.removeCallbacks(again) }
            }
            true
        })
    }

    private companion object {
        const val CONF = "lean.conf"
        var session: Session? = null  // survives the activity being recreated
    }
}
