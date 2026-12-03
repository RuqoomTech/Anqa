package com.ruqoomtech.anqa

// MainActivity's arguments for the native side (#83, #92): the runtime, then a game pack's id.
// A game without a runtime runs on the PS1 runtime, the only one with packs; the native side
// checks both against what the app packages.
fun launchArguments(runtime: String?, game: String?): Array<String> = when {
    game != null -> arrayOf(runtime ?: "ps1", game)
    runtime != null -> arrayOf(runtime)
    else -> emptyArray()
}
