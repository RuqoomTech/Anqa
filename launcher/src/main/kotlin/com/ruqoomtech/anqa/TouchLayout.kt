package com.ruqoomtech.anqa

import org.json.JSONException
import org.json.JSONObject

// A touch layout (#44): where each on-screen button sits. Plain Kotlin and org.json, no other
// Android calls, so JVM tests cover it (ADR 0009).
//
// Distances are in units of the view's short side, so a layout keeps its shape in portrait and
// landscape. `anchor` is the edge x is measured from: "left", "right" or "center" (x signed,
// + toward the right). y is measured up from the bottom edge. Left always means the screen's
// left: positions never mirror for right-to-left languages.
//
//   {"version": 1, "buttons": [{"name": "south", "anchor": "right", "x": 0.22, "y": 0.14, "size": 0.13}]}
class TouchButton(val name: String, val bit: Int, val anchor: String, val x: Float, val y: Float, val size: Float) {
    fun centerX(width: Int, height: Int): Float {
        val s = minOf(width, height) * x
        return when (anchor) {
            "left" -> s
            "right" -> width - s
            else -> width / 2f + s
        }
    }

    fun centerY(width: Int, height: Int): Float = height - minOf(width, height) * y

    fun radius(width: Int, height: Int): Float = minOf(width, height) * size / 2

    fun contains(px: Float, py: Float, width: Int, height: Int): Boolean {
        val dx = px - centerX(width, height)
        val dy = py - centerY(width, height)
        val r = radius(width, height)
        return dx * dx + dy * dy <= r * r
    }
}

class TouchLayout(val buttons: List<TouchButton>) {
    // The PHAL_BTN_* bits of every button under any of the first `count` points, in a view of
    // width x height pixels.
    fun buttonsAt(xs: FloatArray, ys: FloatArray, count: Int, width: Int, height: Int): Int {
        var bits = 0
        for (b in buttons) {
            for (i in 0 until count) {
                if (b.contains(xs[i], ys[i], width, height)) {
                    bits = bits or b.bit
                    break
                }
            }
        }
        return bits
    }

    companion object {
        // PHAL_BTN_* in host/include/phal.h (TouchLayoutTest checks they still match).
        val BITS = mapOf(
            "south" to (1 shl 0), "east" to (1 shl 1), "west" to (1 shl 2), "north" to (1 shl 3),
            "left_shoulder" to (1 shl 4), "right_shoulder" to (1 shl 5),
            "left_stick" to (1 shl 6), "right_stick" to (1 shl 7),
            "start" to (1 shl 8), "select" to (1 shl 9), "guide" to (1 shl 10),
            "up" to (1 shl 11), "down" to (1 shl 12), "left" to (1 shl 13), "right" to (1 shl 14),
        )
        private val ANCHORS = setOf("left", "right", "center")

        // Throws IllegalArgumentException, with the reason, for anything but a valid layout.
        fun parse(json: String): TouchLayout {
            try {
                val root = JSONObject(json)
                require(root.getInt("version") == 1) { "unknown version ${root.get("version")}" }
                val list = root.getJSONArray("buttons")
                require(list.length() > 0) { "no buttons" }
                val seen = mutableSetOf<String>()
                val buttons = (0 until list.length()).map { i ->
                    val o = list.getJSONObject(i)
                    val name = o.getString("name")
                    val bit = requireNotNull(BITS[name]) { "unknown button \"$name\"" }
                    require(seen.add(name)) { "button \"$name\" twice" }
                    val anchor = o.getString("anchor")
                    require(anchor in ANCHORS) { "$name: unknown anchor \"$anchor\"" }
                    val x = o.getDouble("x").toFloat()
                    val y = o.getDouble("y").toFloat()
                    val size = o.getDouble("size").toFloat()
                    val xMin = if (anchor == "center") -1f else 0f
                    require(x in xMin..1f) { "$name: x $x out of range" }
                    require(y in 0f..1f) { "$name: y $y out of range" }
                    require(size > 0f && size <= 0.5f) { "$name: size $size out of range" }
                    TouchButton(name, bit, anchor, x, y, size)
                }
                return TouchLayout(buttons)
            } catch (e: JSONException) {
                throw IllegalArgumentException("touch layout: ${e.message}", e)
            }
        }
    }
}
