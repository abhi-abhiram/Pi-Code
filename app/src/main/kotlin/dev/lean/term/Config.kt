package dev.lean.term

import java.io.File

/** ~/lean.conf: plain "name = value" lines, re-read whenever the file changes. */
class Config(private val file: File) {
    var font = 13f
    var cursor = 0xffffffff.toInt()
    var select = 0xff264f78.toInt()
    var bar = 0xff141414.toInt()
    var barText = 0xffb0b0b0.toInt()
    var keys = KEYS
    val palette = BASE.copyOf()
    val fg get() = palette[16]
    val bg get() = palette[17]

    init {
        if (!file.exists()) file.writeBytes(DEFAULT.toByteArray())
        load()
    }

    /** Bad lines are ignored, and anything missing falls back to its default. */
    fun load() {
        font = 13f
        cursor = 0xffffffff.toInt()
        select = 0xff264f78.toInt()
        bar = 0xff141414.toInt()
        barText = 0xffb0b0b0.toInt()
        keys = KEYS
        System.arraycopy(BASE, 0, palette, 0, BASE.size)
        val text = try { String(file.readBytes()) } catch (e: Exception) { "" }
        for (line in text.split('\n')) {
            val eq = line.indexOf('=')
            if (eq < 1 || line.trim().startsWith("#")) continue
            val name = line.substring(0, eq).trim()
            val v = line.substring(eq + 1).trim()
            when (name) {
                "font" -> font = clampFont(v.toFloatOrNull() ?: font)
                "text" -> palette[16] = colour(v, palette[16])
                "background" -> palette[17] = colour(v, palette[17])
                "cursor" -> cursor = colour(v, cursor)
                "selection" -> select = colour(v, select)
                "bar" -> bar = colour(v, bar)
                "bar_text" -> barText = colour(v, barText)
                "keys" -> keys = v
                else -> if (name.startsWith("color")) {
                    val i = name.substring(5).toIntOrNull() ?: -1
                    if (i in 0..15) palette[i] = colour(v, palette[i])
                }
            }
        }
    }

    /** Pinch zoom writes back here, so the file always matches the screen. */
    fun saveFont(size: Float) {
        font = clampFont(size)
        val line = "font = " + Math.round(font * 2) / 2f
        val old = try { String(file.readBytes()) } catch (e: Exception) { "" }
        val out = StringBuilder()
        var done = false
        for (l in old.trimEnd().split('\n')) {
            val mine = l.substringBefore('=', "").trim() == "font"
            if (mine && done) continue
            out.append(if (mine) line else l).append('\n')
            done = done || mine
        }
        if (!done) out.append(line).append('\n')
        try { file.writeBytes(out.toString().toByteArray()) } catch (e: Exception) { }
    }

    private fun colour(s: String, old: Int): Int {
        val hex = s.trimStart('#')
        val v = if (hex.length == 6) hex.toIntOrNull(16) else null
        return if (v == null) old else 0xff000000.toInt() or v
    }

    companion object {
        const val KEYS = "ESC TAB CTRL ALT \u2190 \u2193 \u2191 \u2192 PASTE"

        fun clampFont(f: Float) = Math.max(6f, Math.min(32f, f))

        private val BASE = intArrayOf(
            0x1c1c1c, 0xff6b6b, 0x7ee787, 0xf2cc60, 0x6cb6ff, 0xd2a8ff, 0x56d4dd, 0xc9c9c9,
            0x6e6e6e, 0xff9492, 0xa5f3ad, 0xffe08a, 0x9ecbff, 0xe2c5ff, 0x8ae9f0, 0xffffff,
            0xe4e4e4, 0x000000).also { for (i in it.indices) it[i] = it[i] or 0xff000000.toInt() }

        const val DEFAULT = "# Lean Term settings. Changes apply as soon as the file is saved.\n" +
            "font = 13\n" +
            "text = e4e4e4\n" +
            "background = 000000\n" +
            "cursor = ffffff\n" +
            "selection = 264f78\n" +
            "bar = 141414\n" +
            "bar_text = b0b0b0\n" +
            "# Also: HOME END PGUP PGDN. Anything else types itself, e.g. | / - ~\n" +
            "keys = " + KEYS + "\n" +
            "# color0 to color15 set the ANSI colours, e.g.\n" +
            "# color4 = 6cb6ff\n"
    }
}
