package com.ruqoomtech.anqa

import java.io.ByteArrayOutputStream
import java.io.IOException
import java.util.zip.CRC32
import java.util.zip.Inflater
import java.util.zip.ZipEntry
import java.util.zip.ZipOutputStream
import org.junit.jupiter.api.Assertions.assertArrayEquals
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertThrows
import org.junit.jupiter.api.Test

class ZipIndexTest {
    private val track = ByteArray(200_000) { (it / 7 % 251).toByte() }
    private val cue = "FILE \"Game (Track 01).bin\" BINARY\n".toByteArray()

    private fun zip(comment: String? = null): ByteArray {
        val bytes = ByteArrayOutputStream()
        ZipOutputStream(bytes).use { z ->
            z.putNextEntry(ZipEntry("Game (Track 01).bin"))
            z.write(track)
            z.putNextEntry(ZipEntry("sub/"))
            z.putNextEntry(ZipEntry("sub/لعبة.cue").apply {  // stored, with a UTF-8 name
                method = ZipEntry.STORED
                size = cue.size.toLong()
                crc = CRC32().apply { update(cue) }.value
            })
            z.write(cue)
            z.putNextEntry(ZipEntry("sub/x.bin"))
            z.write(byteArrayOf(1, 2, 3))
            comment?.let { z.setComment(it) }
        }
        return bytes.toByteArray()
    }

    private fun reader(b: ByteArray) = { pos: Long, buf: ByteArray ->
        val n = minOf(buf.size.toLong(), b.size - pos).toInt().coerceAtLeast(0)
        System.arraycopy(b, pos.toInt(), buf, 0, n)
        n
    }

    private fun data(b: ByteArray, e: ZipIndex.Entry): ByteArray {
        val at = ZipIndex.dataOffset(e, reader(b)).toInt()
        val packed = b.copyOfRange(at, at + e.packedSize.toInt())
        if (e.method == ZipIndex.STORED) return packed
        val out = ByteArray(e.size.toInt())
        Inflater(true).run {  // raw deflate, as the host reads it
            setInput(packed)
            assertEquals(out.size, inflate(out))
            end()
        }
        return out
    }

    @Test
    fun readsEntries() {
        val b = zip()
        val entries = ZipIndex.entries(b.size.toLong(), reader(b))
        assertEquals(listOf("Game (Track 01).bin", "sub/لعبة.cue", "sub/x.bin"), entries.map { it.name })  // no folder
        assertEquals(listOf(ZipIndex.DEFLATED, ZipIndex.STORED, ZipIndex.DEFLATED), entries.map { it.method })
        assertEquals(track.size.toLong(), entries[0].size)
        assertArrayEquals(track, data(b, entries[0]))
        assertArrayEquals(cue, data(b, entries[1]))
        assertArrayEquals(byteArrayOf(1, 2, 3), data(b, entries[2]))
    }

    @Test
    fun afterAComment() {
        for (comment in listOf("x".repeat(5000), "a fake end record: PK\u0005\u0006, then more than 22 bytes of comment after it")) {
            val b = zip(comment = comment)
            assertEquals(3, ZipIndex.entries(b.size.toLong(), reader(b)).size)
        }
    }

    @Test
    fun besideTheCue() {
        val b = zip()
        val entries = ZipIndex.entries(b.size.toLong(), reader(b))
        assertEquals(listOf("لعبة.cue", "x.bin"), ZipIndex.beside("sub/لعبة.cue", entries).map { it.first })
        assertEquals(listOf("Game (Track 01).bin"), ZipIndex.beside("top.cue", entries).map { it.first })
    }

    @Test
    fun notAZip() {
        val junk = ByteArray(1000) { 7 }
        assertThrows(IOException::class.java) { ZipIndex.entries(junk.size.toLong(), reader(junk)) }
        assertThrows(IOException::class.java) { ZipIndex.entries(3, reader(byteArrayOf(1, 2, 3))) }
        val b = zip()
        val cut = b.copyOf(b.size - 30)  // the end record is gone
        assertThrows(IOException::class.java) { ZipIndex.entries(cut.size.toLong(), reader(cut)) }
    }
}
