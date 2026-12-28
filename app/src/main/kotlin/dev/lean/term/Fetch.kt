package dev.lean.term

import java.io.File
import java.net.HttpURLConnection
import java.net.URL

/** Android has no curl, so setup-pi runs this from the shell through app_process. */
object Fetch {
    @JvmStatic fun main(args: Array<String>) {
        try {
            get(args[0], File(args[1]))
        } catch (e: Throwable) {
            System.err.println("\ndownload: $e")
            System.exit(1)
        }
        System.exit(0)
    }

    private fun get(url: String, to: File) {
        val c = URL(url).openConnection() as HttpURLConnection
        c.connectTimeout = 30000
        c.readTimeout = 60000
        if (c.responseCode != 200) throw Exception("server answered ${c.responseCode}")
        val total = c.contentLength.toLong()
        val from = c.inputStream
        val out = to.outputStream()
        val buf = ByteArray(65536)
        var done = 0L
        var shown = -1L
        while (true) {
            val n = from.read(buf)
            if (n < 0) break
            out.write(buf, 0, n)
            done += n
            val mb = done shr 20
            if (mb != shown) {
                shown = mb
                System.err.print("\r  $mb MB" + if (total > 0) " of ${total shr 20} MB " else " ")
            }
        }
        out.close()
        System.err.println()
        if (total > 0 && done != total) throw Exception("connection dropped at $done of $total bytes")
    }
}
