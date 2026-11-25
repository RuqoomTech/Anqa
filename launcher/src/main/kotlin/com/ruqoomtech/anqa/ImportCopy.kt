package com.ruqoomtech.anqa

import java.io.File
import java.io.FileOutputStream
import java.io.IOException
import java.io.InputStream
import java.nio.file.FileAlreadyExistsException
import java.nio.file.Files
import java.util.UUID
import java.util.concurrent.atomic.AtomicBoolean

// Copies a file the user picked (#46) into the imports directory. Plain Kotlin, no Android
// calls, so JVM tests cover it (ADR 0009). The copy goes to a hidden `.import-<random>.part`
// and is renamed only once complete and synced, so a cut-short copy never looks like a file.
object ImportCopy {
    class NotEnoughSpace(val needed: Long, val free: Long) : IOException("needs $needed bytes, $free free")
    class Cancelled : Exception("import cancelled")

    private const val MAX_BYTES = 255  // ext4 and f2fs name limit
    private const val MAX_EXT_BYTES = 16  // a longer "extension" is just part of the name
    private const val BUFFER = 1 shl 20

    // A file name from a provider's display name: never a path, never hidden, never empty.
    fun safeName(display: String?): String {
        val last = display.orEmpty().substringAfterLast('/').substringAfterLast('\\')
        val clean = last.map { if (Character.isISOControl(it) || it in ":*?\"<>|") '_' else it }
            .joinToString("").trim(' ', '.')
        if (clean.isEmpty()) return "import"
        val (stem, ext) = split(clean)
        return capped(stem, ext)
    }

    // Copies `input` into `dir` under `displayName`'s safe name, `name (1).ext` and so on if
    // taken; never overwrites. `size` is -1 when unknown. `onProgress` gets the bytes copied so
    // far after each chunk. Throws NotEnoughSpace before writing anything, Cancelled once
    // `cancel` is set, IOException if a known size doesn't match the stream; on any failure the
    // temp file is gone.
    fun copy(
        dir: File, displayName: String?, size: Long, input: InputStream, cancel: AtomicBoolean,
        freeBytes: Long, onProgress: (Long) -> Unit,
    ): File {
        if (size >= 0 && size > freeBytes) throw NotEnoughSpace(size, freeBytes)
        if (!dir.isDirectory && !dir.mkdirs()) throw IOException("can't create $dir")
        val temp = File(dir, ".import-${UUID.randomUUID()}.part")
        var kept = false
        try {
            FileOutputStream(temp).use { out ->
                val buffer = ByteArray(BUFFER)
                var copied = 0L
                while (true) {
                    if (cancel.get()) throw Cancelled()
                    val n = input.read(buffer)
                    if (n < 0) break
                    out.write(buffer, 0, n)
                    copied += n
                    onProgress(copied)
                }
                // A stream that ends early (the source cut short) is a failed import, not a short file.
                if (size >= 0 && copied != size) throw IOException("got $copied of $size bytes")
                out.fd.sync()
            }
            if (cancel.get()) throw Cancelled()  // set during the last read or the sync
            val target = moveToFreeName(temp, dir, safeName(displayName))
            kept = true
            return target
        } finally {
            if (!kept) temp.delete()
        }
    }

    // Leftover temp files from a copy the process didn't finish. safeName never starts a name
    // with a dot, so nothing imported matches.
    fun sweepStale(dir: File) {
        dir.listFiles { f -> f.name.startsWith(".") && f.name.endsWith(".part") }?.forEach { it.delete() }
    }

    private fun moveToFreeName(temp: File, dir: File, name: String): File {
        val (stem, ext) = split(name)
        val home = dir.canonicalFile
        for (n in 0..9999) {
            val target = File(dir, if (n == 0) name else capped(stem, ext, " ($n)"))
            if (target.canonicalFile.parentFile != home) throw IOException("$target is outside $dir")
            try {
                Files.move(temp.toPath(), target.toPath())  // no REPLACE_EXISTING: fails if taken
                return target
            } catch (e: FileAlreadyExistsException) {
                // taken: try the next suffix
            }
        }
        throw IOException("no free name for $name in $dir")
    }

    private fun split(name: String): Pair<String, String> {
        val dot = name.lastIndexOf('.')
        if (dot <= 0) return name to ""
        val ext = name.substring(dot)
        return if (ext.toByteArray().size <= MAX_EXT_BYTES) name.substring(0, dot) to ext else name to ""
    }

    // stem + suffix + ext in at most MAX_BYTES of UTF-8, cutting whole code points off the stem.
    private fun capped(stem: String, ext: String, suffix: String = ""): String {
        val room = MAX_BYTES - (suffix + ext).toByteArray().size
        var s = stem
        while (s.toByteArray().size > room) s = s.substring(0, s.offsetByCodePoints(s.length, -1))
        s = s.trimEnd(' ', '.')
        if (s.isEmpty()) s = "import"
        return s + suffix + ext
    }
}
