package com.ruqoomtech.anqa

import org.junit.jupiter.api.Assertions.assertEquals
import org.junit.jupiter.api.Assertions.assertThrows
import org.junit.jupiter.api.Assertions.assertTrue
import org.junit.jupiter.api.Test
import java.io.File

// The touch layout (#44): the shipped layout, every way a layout is refused, the hit test, and
// the button bits against the host's PHAL_BTN_* (Gradle runs these from launcher/).
class TouchLayoutTest {
    private fun layout(vararg buttons: String) = """{"version": 1, "buttons": [${buttons.joinToString()}]}"""

    private fun button(name: String, anchor: String = "left", x: Double = 0.2, y: Double = 0.2, size: Double = 0.1) =
        """{"name": "$name", "anchor": "$anchor", "x": $x, "y": $y, "size": $size}"""

    private fun refused(json: String, reason: String) {
        val e = assertThrows(IllegalArgumentException::class.java) { TouchLayout.parse(json) }
        assertTrue(e.message!!.contains(reason), "\"${e.message}\" should say \"$reason\"")
    }

    @Test
    fun shippedLayoutParses() {
        val l = TouchLayout.parse(File("src/main/assets/touch/default.json").readText())
        assertEquals(
            setOf("up", "down", "left", "right", "north", "south", "east", "west", "left_shoulder",
                  "right_shoulder", "start", "select"),
            l.buttons.map { it.name }.toSet(),
        )
        // No two buttons overlap, in portrait or landscape (S26 Ultra sizes).
        for ((w, h) in listOf(1080 to 2340, 2340 to 1080)) {
            for (a in l.buttons) for (b in l.buttons) {
                if (a === b) continue
                val dx = a.centerX(w, h) - b.centerX(w, h)
                val dy = a.centerY(w, h) - b.centerY(w, h)
                val gap = a.radius(w, h) + b.radius(w, h)
                assertTrue(dx * dx + dy * dy > gap * gap, "${a.name} overlaps ${b.name} at ${w}x$h")
            }
        }
    }

    @Test
    fun badLayoutsAreRefused() {
        refused("not json", "touch layout")
        refused("""{"version": 2, "buttons": [${button("south")}]}""", "version")
        refused(layout(), "no buttons")
        refused(layout(button("triangle")), "unknown button")
        refused(layout(button("south"), button("south")), "twice")
        refused(layout(button("south", anchor = "start")), "anchor")
        refused(layout(button("south", x = 1.5)), "x")
        refused(layout(button("south", x = -0.1)), "x")  // only "center" takes a negative x
        refused(layout(button("south", y = -0.1)), "y")
        refused(layout(button("south", size = 0.0)), "size")
        refused(layout(button("south", size = 0.6)), "size")
        refused("""{"version": 1, "buttons": [{"name": "south", "anchor": "left", "x": 0.2, "y": 0.2}]}""", "size")
        TouchLayout.parse(layout(button("start", anchor = "center", x = -0.5)))  // fine
    }

    @Test
    fun hitTest() {
        // South 0.2 from the right edge and 0.2 up, size 0.2: in 2000x1000, centre (1800, 800), radius 100.
        val l = TouchLayout.parse(layout(button("south", "right", 0.2, 0.2, 0.2), button("up", "left", 0.2, 0.2, 0.2)))
        val w = 2000
        val h = 1000
        assertEquals(1800f, l.buttons[0].centerX(w, h))
        assertEquals(800f, l.buttons[0].centerY(w, h))
        fun at(vararg points: Pair<Float, Float>) =
            l.buttonsAt(points.map { it.first }.toFloatArray(), points.map { it.second }.toFloatArray(), points.size, w, h)
        assertEquals(0, at())
        assertEquals(1, at(1800f to 800f))
        assertEquals(1, at(1800f to 700f))  // on the edge
        assertEquals(0, at(1800f to 699f))
        assertEquals(0, at(1000f to 500f))
        assertEquals(1 or (1 shl 11), at(1850f to 820f, 200f to 800f))  // two fingers
        assertEquals(1, at(1800f to 800f, 1790f to 810f))  // two fingers, one button
        // Only the first `count` points.
        assertEquals(0, l.buttonsAt(floatArrayOf(5f, 1800f), floatArrayOf(5f, 800f), 1, w, h))
        // Left is the screen's left in every orientation: the same layout in portrait.
        assertEquals(800f, TouchLayout.parse(layout(button("south", "right", 0.2, 0.2, 0.2))).buttons[0].centerX(1000, 2000))
    }

    @Test
    fun bitsMatchTheHost() {
        val defines = Regex("""#define PHAL_BTN_(\w+)\s+\(1u << (\d+)\)""")
            .findAll(File("../host/include/phal.h").readText())
            .associate { it.groupValues[1].lowercase() to (1 shl it.groupValues[2].toInt()) }
        val host = defines.mapKeys { (name, _) -> name.removePrefix("dpad_") }
        assertEquals(host, TouchLayout.BITS)
    }
}
