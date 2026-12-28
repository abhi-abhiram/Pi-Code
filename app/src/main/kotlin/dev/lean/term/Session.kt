package dev.lean.term

import java.io.File
import java.util.concurrent.LinkedBlockingQueue

/** One shell on one pty, plus the terminal it draws into. Lives as long as the process does. */
class Session(home: File, tmp: File, bin: File, apk: String, var rows: Int, var cols: Int) {
    @Volatile var onChange: Runnable? = null
    val started = System.nanoTime()
    @Volatile var onExit: Runnable? = null
    @Volatile var alive = true
        private set

    private val lock = Object()
    private var h = Native.create(rows, cols, 3000)
    private val fd: Int
    private val out = LinkedBlockingQueue<ByteArray>()

    init {
        home.mkdirs()
        val rc = File(home, ".shrc")
        if (!rc.exists()) rc.writeBytes(SHRC.toByteArray())
        val env = HashMap(System.getenv())
        env["HOME"] = home.path
        env["TMPDIR"] = tmp.path
        env["ENV"] = rc.path
        env["TERM"] = "xterm-256color"
        env["COLORTERM"] = "truecolor"
        env["PATH"] = bin.path + ":" + (env["PATH"] ?: "/system/bin")
        env["LEAN_APK"] = apk
        env["LANG"] = "en_US.UTF-8"
        val list = arrayOfNulls<String>(env.size)
        var i = 0
        for (e in env.entries) list[i++] = e.key + "=" + e.value
        @Suppress("UNCHECKED_CAST")
        val r = Native.spawn(SHELL, home.path, list as Array<String>, rows, cols)
        if (r < 0) {
            fd = -1
            alive = false
            val msg = "Could not start the shell (error ${-r}).\r\n".toByteArray()
            Native.feed(h, msg, msg.size)
        } else {
            fd = r.toInt()
            val pid = (r shr 32).toInt()
            Thread(Runnable { readLoop(pid) }, "pty-read").start()
            Thread(Runnable { writeLoop() }, "pty-write").start()
        }
    }

    private fun readLoop(pid: Int) {
        val buf = ByteArray(16384)
        while (true) {
            val n = Native.read(fd, buf)
            if (n <= 0) break
            val reply = synchronized(lock) { if (h == 0L) null else Native.feed(h, buf, n) }
            if (reply != null) out.put(reply)
            onChange?.run()
        }
        Native.waitFor(pid)
        val bye = "\r\n\u001b[0;2m[shell closed, press any key]".toByteArray()
        synchronized(lock) { if (h != 0L) Native.feed(h, bye, bye.size) }
        alive = false
        out.put(ByteArray(0))  // stops the writer, which then closes the pty
        onExit?.run()
    }

    private fun writeLoop() {
        while (true) {
            val b = out.take()
            if (b.isEmpty()) break
            Native.write(fd, b)
        }
        synchronized(lock) { Native.close(fd) }
    }

    fun write(b: ByteArray) { if (alive && b.isNotEmpty()) out.put(b) }

    fun write(s: String) = write(s.toByteArray())

    fun resize(r: Int, c: Int) = synchronized(lock) {
        if (h != 0L && (r != rows || c != cols)) {
            rows = r
            cols = c
            Native.resize(h, if (alive) fd else -1, r, c)
        }
    }

    fun snapshot(offset: Int, into: IntArray) = synchronized(lock) {
        if (h != 0L) Native.snapshot(h, offset, into)
    }

    fun text(r0: Int, c0: Int, r1: Int, c1: Int): String =
        synchronized(lock) { if (h == 0L) null else Native.text(h, r0, c0, r1, c1) } ?: ""

    fun free() = synchronized(lock) {
        if (h != 0L) Native.destroy(h)
        h = 0L
    }

    companion object {
        const val SHELL = "/system/bin/sh"

        /** Written once to ~/.shrc; after that the file belongs to the user. */
        const val SHRC = "[ -f /system/etc/mkshrc ] && . /system/etc/mkshrc\n" +
            "set -U  # edit accented and Indic text correctly\n" +
            "alias ls='ls --color=auto'\n" +
            "alias ll='ls -la'\n" +
            "PS1=\$'\\001\\r\\001\\e[36m\\001\$(case \$PWD in \"\$HOME\") echo \"~\";; *) echo \"\${PWD##*/}\";; esac)\\001\\e[0m\\001 \$ '\n"
    }
}
