package com.ruqoomtech.anqa

import android.os.Bundle
import android.view.ViewGroup
import org.libsdl.app.SDLActivity

// SDL hosts the app (ADR 0007, #40): SDLActivity loads the native libraries and runs SDL_main
// from the last one, libanqa_host.so, on its own thread. The touch buttons (#44) go over SDL's
// surface, in the layout SDLActivity made.
class MainActivity : SDLActivity() {
    override fun getLibraries(): Array<String> = arrayOf("SDL3", "anqa_host")

    // The runtime to run, from `--es runtime ps1` (#83), and a game pack from `--es game <id>`
    // (#92); the native side accepts only those packaged with the app, and runs the test
    // runtime without either.
    override fun getArguments(): Array<String> = launchArguments(intent?.getStringExtra("runtime"), intent?.getStringExtra("game"))

    override fun onCreate(savedInstanceState: Bundle?) {
        DumpFiles.init(this)  // before SDL starts the runtime, which opens imports through it
        super.onCreate(savedInstanceState)
        val parent = SDLActivity.mLayout ?: return  // SDL couldn't start and shows its own message
        val json = assets.open("touch/default.json").bufferedReader().use { it.readText() }
        val full = ViewGroup.LayoutParams(ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT)
        parent.addView(TouchOverlay(this, TouchLayout.parse(json)), full)
    }
}
