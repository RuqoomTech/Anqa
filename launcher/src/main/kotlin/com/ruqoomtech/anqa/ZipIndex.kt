package com.ruqoomtech.anqa

import java.io.IOException

// The entries of a zip archive, from its central directory, so a zipped dump plays without
// being extracted (ADR 0020): the host inflates the data. Plain Kotlin over a read-at
// function, so JVM tests cover it (ADR 0009).
object ZipIndex {
    const val STORED = 0
    const val DEFLATED = 8

    data class Entry(val name: String, val method: Int, val packedSize: Long, val size: Long, val headerOffset: Long)

    // `read(pos, buf)` fills buf from pos and returns the bytes read (fewer only at the end).
    // Only entries the host can read: stored or deflated, not encrypted, not ZIP64; no folders.
    fun entries(length: Long, read: (Long, ByteArray) -> Int): List<Entry> {
        val tailSize = minOf(length, 22L + 0xFFFF).toInt()  // the end record and its longest comment
        if (tailSize < 22) throw IOException("not a zip")
        val tail = ByteArray(tailSize)
        if (read(length - tailSize, tail) != tailSize) throw IOException("short read")
        // The end record's comment runs to the file's end: that tells it from its bytes in a comment.
        val end = (tailSize - 22 downTo 0).firstOrNull {
            u32(tail, it) == 0x06054b50L && it + 22 + u16(tail, it + 20) == tailSize
        } ?: throw IOException("not a zip")
        val count = u16(tail, end + 10)
        val dirSize = u32(tail, end + 12)
        val dirOffset = u32(tail, end + 16)
        // shortcut: no ZIP64 (archives and entries over 4 GiB); PS1 dumps never need it.
        if (count == 0xFFFF || dirOffset == 0xFFFFFFFFL) throw IOException("ZIP64 isn't supported")
        if (dirOffset + dirSize > length) throw IOException("bad central directory")
        val dir = ByteArray(dirSize.toInt())
        if (read(dirOffset, dir) != dir.size) throw IOException("short read")
        val out = mutableListOf<Entry>()
        var p = 0
        repeat(count) {
            if (p + 46 > dir.size || u32(dir, p) != 0x02014b50L) throw IOException("bad central directory")
            val flags = u16(dir, p + 8)
            val method = u16(dir, p + 10)
            val packed = u32(dir, p + 20)
            val size = u32(dir, p + 24)
            val nameLen = u16(dir, p + 28)
            val offset = u32(dir, p + 42)
            if (p + 46 + nameLen > dir.size) throw IOException("bad central directory")
            // shortcut: names without the UTF-8 flag read as ISO-8859-1, not CP437; Redump's are ASCII.
            val name = String(dir, p + 46, nameLen, if (flags and 0x800 != 0) Charsets.UTF_8 else Charsets.ISO_8859_1)
            val usable = flags and 1 == 0 && (method == STORED || method == DEFLATED) &&
                0xFFFFFFFFL !in listOf(packed, size, offset) && !name.endsWith("/")
            if (usable) out += Entry(name, method, packed, size, offset)
            p += 46 + nameLen + u16(dir, p + 30) + u16(dir, p + 32)
        }
        return out
    }

    // Where an entry's data starts: after its local header, whose lengths may differ from the
    // central directory's.
    fun dataOffset(e: Entry, read: (Long, ByteArray) -> Int): Long {
        val h = ByteArray(30)
        if (read(e.headerOffset, h) != h.size || u32(h, 0) != 0x04034b50L) throw IOException("bad local header")
        return e.headerOffset + 30 + u16(h, 26) + u16(h, 28)
    }

    // The entries in the same folder of the archive as `cue`, by their names there: what a CUE
    // sheet's FILE names mean.
    fun beside(cue: String, entries: List<Entry>): List<Pair<String, Entry>> {
        val prefix = cue.substringBeforeLast('/', "").let { if (it.isEmpty()) "" else "$it/" }
        return entries.filter { it.name.startsWith(prefix) && '/' !in it.name.substring(prefix.length) }
            .map { it.name.substring(prefix.length) to it }
    }

    private fun u16(b: ByteArray, i: Int) = (b[i].toInt() and 0xff) or ((b[i + 1].toInt() and 0xff) shl 8)
    private fun u32(b: ByteArray, i: Int) = (u16(b, i).toLong()) or (u16(b, i + 2).toLong() shl 16)
}
