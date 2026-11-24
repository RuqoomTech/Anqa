package com.ruqoomtech.anqa

import org.libsdl.app.SDLActivity

// SDL hosts the app (ADR 0007, #40): SDLActivity loads the native libraries and runs SDL_main
// from the last one, libanqa_host.so, on its own thread.
class MainActivity : SDLActivity() {
    override fun getLibraries(): Array<String> = arrayOf("SDL3", "anqa_host")
}
