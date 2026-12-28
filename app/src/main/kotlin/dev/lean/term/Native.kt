package dev.lean.term

/** The C side. See jni.c. */
object Native {
    init { System.loadLibrary("term") }

    @JvmStatic external fun create(rows: Int, cols: Int, history: Int): Long
    @JvmStatic external fun destroy(h: Long)
    @JvmStatic external fun spawn(cmd: String, cwd: String, env: Array<String>, rows: Int, cols: Int): Long
    @JvmStatic external fun read(fd: Int, buf: ByteArray): Int
    @JvmStatic external fun write(fd: Int, buf: ByteArray)
    @JvmStatic external fun waitFor(pid: Int): Int
    @JvmStatic external fun close(fd: Int)
    @JvmStatic external fun feed(h: Long, buf: ByteArray, n: Int): ByteArray?
    @JvmStatic external fun resize(h: Long, fd: Int, rows: Int, cols: Int)
    @JvmStatic external fun snapshot(h: Long, offset: Int, out: IntArray)
    @JvmStatic external fun palette(colours: IntArray)
    @JvmStatic external fun text(h: Long, r0: Int, c0: Int, r1: Int, c1: Int): String?
}
