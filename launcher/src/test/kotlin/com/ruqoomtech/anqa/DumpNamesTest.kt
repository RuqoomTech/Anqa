package com.ruqoomtech.anqa

import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertFalse
import org.junit.jupiter.api.Assertions.assertNull
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test

class DumpNamesTest {
    private val folder = listOf(
        "Game (USA).cue" to 1,
        "Game (USA) (Track 01).bin" to 2,
        "game (usa) (track 02).bin" to 3,
        "Twice.bin" to 4,
        "TWICE.bin" to 5,
    )

    @Test
    fun exactName() {
        assertEquals(2, DumpNames.beside("Game (USA) (Track 01).bin", folder))
        assertEquals(4, DumpNames.beside("Twice.bin", folder))  // exact wins over a case match
    }

    @Test
    fun caseDiffers() {
        assertEquals(3, DumpNames.beside("Game (USA) (Track 02).bin", folder))
        assertEquals(2, DumpNames.beside("GAME (USA) (TRACK 01).BIN", folder))
    }

    @Test
    fun noneOrSeveral() {
        assertNull(DumpNames.beside("Game (USA) (Track 03).bin", folder))
        assertNull(DumpNames.beside("twice.bin", folder))  // two case matches: which one is unclear
        assertNull(DumpNames.beside("x", emptyList<Pair<String, Int>>()))
    }

    @Test
    fun onlyBesideTheCue() {
        assertNull(DumpNames.beside("sub/Twice.bin", folder + ("sub/Twice.bin" to 6)))
    }

    @Test
    fun scanFindsGamesAndBios() {
        val top = listOf(
            DumpNames.Entry("Zed.cue", "z"),
            DumpNames.Entry("Zed.bin", "zb", size = 300_000_000),
            DumpNames.Entry("scph.bin", "b1", size = DumpNames.BIOS_BYTES),
            DumpNames.Entry("notes.txt", "n", size = 10),
            DumpNames.Entry("Mid (USA).ZIP", "m", size = 400_000_000),
            DumpNames.Entry("Racer", "d1", isDir = true),
            DumpNames.Entry("bios", "d2", isDir = true),
        )
        val sub = mapOf(
            "d1" to listOf(DumpNames.Entry("Racer.CUE", "r"), DumpNames.Entry("Deeper", "d3", isDir = true)),
            "d2" to listOf(DumpNames.Entry("another.bin", "b2", size = DumpNames.BIOS_BYTES)),
            "d3" to listOf(DumpNames.Entry("Hidden.cue", "h")),
        )
        val listed = mutableListOf<String>()
        val lib = DumpNames.scan("root", top) { listed += it; sub.getValue(it) }
        assertEquals(listOf("d1", "d2"), listed)  // one level down, not deeper
        assertEquals(
            listOf(DumpNames.Found("Mid (USA).ZIP", "m", "root"), DumpNames.Found("Racer.CUE", "r", "d1"), DumpNames.Found("Zed.cue", "z", "root")),
            lib.games,
        )
        assertEquals(listOf(DumpNames.Found("another.bin", "b2", "d2"), DumpNames.Found("scph.bin", "b1", "root")), lib.bioses)
    }

    @Test
    fun scanEmpty() {
        val lib = DumpNames.scan("root", emptyList()) { error("no folders") }
        assertTrue(lib.games.isEmpty() && lib.bioses.isEmpty())
    }

    @Test
    fun cueSheets() {
        assertTrue(DumpNames.isCue("Game (USA).cue"))
        assertTrue(DumpNames.isCue("GAME.CUE"))
        assertFalse(DumpNames.isCue("Game.bin"))
        assertFalse(DumpNames.isCue("cue"))
        assertTrue(DumpNames.isZip("Game (USA).zip"))
        assertFalse(DumpNames.isZip("Game.7z"))
    }
}
