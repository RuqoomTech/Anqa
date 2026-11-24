package com.ruqoomtech.anqa

import android.annotation.SuppressLint
import android.content.Context
import android.graphics.Canvas
import android.graphics.Paint
import android.view.MotionEvent
import android.view.View

// The on-screen buttons (#44), a view over SDL's surface. It takes every touch, so a finger
// can slide from one button to the next, and hands the buttons held to phal input as the touch
// pad (anqa_host_input_touch) whenever they change. Kept thin: the layout and hit test are in
// TouchLayout, which JVM tests cover.
@SuppressLint("ViewConstructor")  // made in code only, with its layout
class TouchOverlay(context: Context, private val layout: TouchLayout) : View(context) {
    private var held = 0
    private val xs = FloatArray(10)
    private val ys = FloatArray(10)
    private val ring = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        style = Paint.Style.STROKE
        color = 0x99ffffff.toInt()
    }
    private val fill = Paint(Paint.ANTI_ALIAS_FLAG).apply { color = 0x66ffffff }
    private val text = Paint(Paint.ANTI_ALIAS_FLAG).apply {
        color = 0xccffffff.toInt()
        textAlign = Paint.Align.CENTER
    }
    private val labels = mapOf(
        "up" to "▲", "down" to "▼", "left" to "◀", "right" to "▶",
        "left_shoulder" to "L", "right_shoulder" to "R",
        "start" to context.getString(R.string.touch_start), "select" to context.getString(R.string.touch_select),
    )

    init {
        layoutDirection = LAYOUT_DIRECTION_LTR  // positions never mirror, in Arabic too
    }

    @SuppressLint("ClickableViewAccessibility")  // game buttons, not clicks
    override fun onTouchEvent(e: MotionEvent): Boolean {
        val lifted = when (e.actionMasked) {
            MotionEvent.ACTION_UP, MotionEvent.ACTION_POINTER_UP -> e.actionIndex
            else -> -1
        }
        var count = 0
        if (e.actionMasked != MotionEvent.ACTION_CANCEL) {
            for (i in 0 until e.pointerCount) {
                if (i == lifted || count == xs.size) continue
                xs[count] = e.getX(i)
                ys[count] = e.getY(i)
                ++count
            }
        }
        send(layout.buttonsAt(xs, ys, count, width, height))
        return true
    }

    override fun onDetachedFromWindow() {
        send(0)
        super.onDetachedFromWindow()
    }

    private fun send(buttons: Int) {
        if (buttons == held) return
        held = buttons
        nativeButtons(buttons)
        invalidate()
    }

    override fun onDraw(canvas: Canvas) {
        val w = width
        val h = height
        ring.strokeWidth = minOf(w, h) * 0.006f
        for (b in layout.buttons) {
            val cx = b.centerX(w, h)
            val cy = b.centerY(w, h)
            val r = b.radius(w, h)
            canvas.drawCircle(cx, cy, r, if (held and b.bit != 0) fill else ring)
            val label = labels[b.name] ?: continue
            text.textSize = r * if (label.length > 1) 0.5f else 0.9f
            canvas.drawText(label, cx, cy - (text.ascent() + text.descent()) / 2, text)
        }
    }

    companion object {
        // host/android/main.cpp
        @JvmStatic
        external fun nativeButtons(buttons: Int)
    }
}
