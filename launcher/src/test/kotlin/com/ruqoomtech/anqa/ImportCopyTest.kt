package com.ruqoomtech.anqa

import org.junit.jupiter.api.Assertions.assertArrayEquals
import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertThrows
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test
import org.junit.jupiter.api.io.TempDir
import java.io.ByteArrayInputStream
import java.io.File
import java.io.IOException
import java.io.InputStream
import java.util.concurrent.atomic.AtomicBoolean
import kotlin.random.Random

// The import copy (#46): bytes, progress, cancel, failures, space check, names and the sweep.
class ImportCopyTest {
    @TempDir
    lateinit var dir: File

    private fun bytes(n: Int) = Random(46).nextBytes(n)

    private fun names() = dir.list()!!.sorted()

    // Never ends: any read means the copy went past a check it should have failed.
    private val unreadable = object : InputStream() {
        override fun read(): Int = throw AssertionError("read")
        override fun read(b: ByteArray, off: Int, len: Int): Int = throw AssertionError("read")
    }

    private fun copy(name: String?, data: ByteArray, size: Long = data.size.toLong()) =
        ImportCopy.copy(dir, name, size, ByteArrayInputStream(data), AtomicBoolean(false), Long.MAX_VALUE) {}

    @Test
    fun copiesBytesAndReportsProgress() {
        val data = bytes(3 * 1024 * 1024 + 7)
        val progress = mutableListOf<Long>()
        val file = ImportCopy.copy(dir, "game.iso", data.size.toLong(), ByteArrayInputStream(data), AtomicBoolean(false),
            Long.MAX_VALUE) { progress += it }
        assertEquals(File(dir, "game.iso"), file)
        assertArrayEquals(data, file.readBytes())
        assertTrue(progress.zipWithNext().all { (a, b) -> b > a }, "$progress")
        assertEquals(data.size.toLong(), progress.last())
        assertEquals(listOf("game.iso"), names())
    }

    @Test
    fun unknownSizeCopiesWholeStream() {
        val data = bytes(2 * 1024 * 1024 + 1)
        assertArrayEquals(data, copy("disc.bin", data, size = -1).readBytes())
        assertEquals(listOf("disc.bin"), names())
    }

    @Test
    fun cancelMidwayLeavesNoFile() {
        val cancel = AtomicBoolean(false)
        var chunks = 0
        assertThrows(ImportCopy.Cancelled::class.java) {
            ImportCopy.copy(dir, "game.iso", -1, ByteArrayInputStream(bytes(4 * 1024 * 1024)), cancel, Long.MAX_VALUE) {
                chunks++
                cancel.set(true)
            }
        }
        assertEquals(1, chunks)
        assertEquals(emptyList<String>(), names())
    }

    @Test
    fun cancelAtTheEndPublishesNothing() {
        // Cancel pressed while the last read waits for the end of the stream.
        val cancel = AtomicBoolean(false)
        val input = object : InputStream() {
            val data = ByteArrayInputStream(bytes(1000))
            override fun read(): Int = throw AssertionError("bulk reads only")
            override fun read(b: ByteArray, off: Int, len: Int): Int =
                data.read(b, off, len).also { if (it < 0) cancel.set(true) }
        }
        assertThrows(ImportCopy.Cancelled::class.java) {
            ImportCopy.copy(dir, "game.iso", 1000, input, cancel, Long.MAX_VALUE) {}
        }
        assertEquals(emptyList<String>(), names())
    }

    @Test
    fun readErrorDeletesTemp() {
        val failing = object : InputStream() {
            var left = 1024 * 1024 + 5
            override fun read(): Int = throw AssertionError("bulk reads only")
            override fun read(b: ByteArray, off: Int, len: Int): Int {
                if (left == 0) throw IOException("provider went away")
                val n = minOf(len, left)
                left -= n
                return n
            }
        }
        val e = assertThrows(IOException::class.java) {
            ImportCopy.copy(dir, "game.iso", 4L shl 20, failing, AtomicBoolean(false), Long.MAX_VALUE) {}
        }
        assertEquals("provider went away", e.message)
        assertEquals(emptyList<String>(), names())
    }

    @Test
    fun streamShorterOrLongerThanSizeFails() {
        for (actual in listOf(500, 1500)) {
            val e = assertThrows(IOException::class.java) {
                ImportCopy.copy(dir, "game.iso", 1000, ByteArrayInputStream(bytes(actual)), AtomicBoolean(false), Long.MAX_VALUE) {}
            }
            assertEquals("got $actual of 1000 bytes", e.message)
            assertEquals(emptyList<String>(), names())
        }
    }

    @Test
    fun notEnoughSpaceFailsBeforeWriting() {
        val e = assertThrows(ImportCopy.NotEnoughSpace::class.java) {
            ImportCopy.copy(dir, "game.iso", 1000, unreadable, AtomicBoolean(false), 999) {}
        }
        assertEquals(1000, e.needed)
        assertEquals(emptyList<String>(), names())
        // Exactly enough is fine.
        assertEquals("ok.bin", ImportCopy.copy(dir, "ok.bin", 3, ByteArrayInputStream(bytes(3)), AtomicBoolean(false), 3) {}.name)
    }

    @Test
    fun safeNameBlocksPathTraversal() {
        assertEquals("x.xml", ImportCopy.safeName("../../shared_prefs/x.xml"))
        assertEquals("c.iso", ImportCopy.safeName("a/b\\c.iso"))
        assertEquals("passwd", ImportCopy.safeName("/etc/passwd"))
        for (bad in listOf(null, "", ".", "..", "...", "dir/", " . ")) {
            assertEquals("import", ImportCopy.safeName(bad), "\"$bad\"")
        }
        // Traversal through copy lands inside the directory.
        assertEquals(File(dir, "x.xml"), copy("../../shared_prefs/x.xml", bytes(10)))
    }

    @Test
    fun safeNameCleansCharacters() {
        assertEquals("a_b_c.iso", ImportCopy.safeName("a\u0000b\nc.iso"))
        assertEquals("a_b_c_d_e_f_g_h.bin", ImportCopy.safeName("a:b*c?d\"e<f>g|h.bin"))
        assertEquals("hidden.iso", ImportCopy.safeName("..hidden.iso"))
        assertEquals("game.iso", ImportCopy.safeName("  game.iso. "))
        assertEquals("لعبة رائعة.iso", ImportCopy.safeName("لعبة رائعة.iso"))
        // 150 Arabic letters = 300 bytes: cut to 255 bytes, whole letters, extension kept.
        val long = ImportCopy.safeName("ع".repeat(150) + ".iso")
        assertTrue(long.toByteArray().size <= 255, "${long.toByteArray().size} bytes")
        assertEquals("ع".repeat(125) + ".iso", long)
        // Emoji are two UTF-16 units: never cut in half.
        val emoji = ImportCopy.safeName("😀".repeat(70) + ".iso")
        assertEquals("😀".repeat(62) + ".iso", emoji)
    }

    @Test
    fun collisionAddsSuffix() {
        val first = bytes(100)
        copy("game.iso", first)
        val second = copy("game.iso", bytes(200))
        val third = copy("game.iso", bytes(300))
        assertEquals("game (1).iso", second.name)
        assertEquals("game (2).iso", third.name)
        assertArrayEquals(first, File(dir, "game.iso").readBytes())  // never overwritten
        copy("README", bytes(1))
        assertEquals("README (1)", copy("README", bytes(1)).name)  // no extension
        // A full-length name still fits with its suffix.
        val long = "ع".repeat(150) + ".iso"
        copy(long, bytes(1))
        val suffixed = copy(long, bytes(1)).name
        assertTrue(suffixed.endsWith(" (1).iso") && suffixed.toByteArray().size <= 255, suffixed)
    }

    @Test
    fun sweepRemovesOnlyStaleTemps() {
        for (name in listOf(".import-1234.part", ".other.part", "game.part", "game.iso", ".hidden")) {
            File(dir, name).writeText(name)
        }
        ImportCopy.sweepStale(dir)
        assertEquals(listOf(".hidden", "game.iso", "game.part"), names())
        ImportCopy.sweepStale(File(dir, "missing"))  // no directory yet: nothing to do
    }
}
