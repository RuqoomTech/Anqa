package com.ruqoomtech.anqa

import android.os.Bundle
import org.libsdl.app.SDLActivity

// SDL hosts the app (ADR 0007, #40): SDLActivity loads the native libraries and runs SDL_main
// from the last one, libanqa_host.so, on its own thread. The touch buttons (#44) go over SDL's
// surface, in the layout SDLActivity made.
class MainActivity : SDLActivity() {
    override fun getLibraries(): Array<String> = arrayOf("SDL3", "anqa_host")

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val parent = SDLActivity.mLayout ?: return  // SDL couldn't start and shows its own message
        val json = assets.open("touch/default.json").bufferedReader().use { it.readText() }
        parent.addView(TouchOverlay(this, TouchLayout.parse(json)))
    }
}
