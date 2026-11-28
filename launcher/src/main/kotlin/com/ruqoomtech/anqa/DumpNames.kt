package com.ruqoomtech.anqa

// The games and BIOS files in the user's games folder, and which file a runtime's imports path
// names (ADR 0019). Plain Kotlin, no Android calls, so JVM tests cover it (ADR 0009).
object DumpNames {
    // The fixed names the PS1 runtime asks for (runtimes/ps1/plugin.cpp).
    const val BIOS = "ps1-bios.bin"
    const val DISC = "ps1-disc.cue"
    const val BIOS_BYTES = 512L * 1024  // every PS1 BIOS dump is this size

    // A file or folder in the games folder, as the document provider lists it.
    data class Entry(val name: String, val id: String, val isDir: Boolean = false, val size: Long = -1)

    // A game (its CUE sheet, or a zip holding one) or a BIOS file, and the folder it is in
    // (where a CUE's BINs are).
    data class Found(val name: String, val id: String, val dirId: String)

    class Library(val games: List<Found>, val bioses: List<Found>)

    fun isCue(name: String) = name.endsWith(".cue", ignoreCase = true)

    fun isZip(name: String) = name.endsWith(".zip", ignoreCase = true)

    // The CUE sheets, zips (each may hold a game; ADR 0020) and BIOS-sized files at the top of
    // the folder and one level down (a game per subfolder, or a bios subfolder), each sorted by
    // name. `list` gives a subfolder's entries.
    fun scan(rootId: String, top: List<Entry>, list: (String) -> List<Entry>): Library {
        val games = mutableListOf<Found>()
        val bioses = mutableListOf<Found>()
        fun add(dirId: String, entries: List<Entry>) {
            for (e in entries) {
                if (e.isDir) continue
                if (isCue(e.name) || isZip(e.name)) games += Found(e.name, e.id, dirId)
                else if (e.size == BIOS_BYTES) bioses += Found(e.name, e.id, dirId)
            }
        }
        add(rootId, top)
        for (d in top) if (d.isDir) add(d.id, list(d.id))
        return Library(games.sortedBy { it.name }, bioses.sortedBy { it.name })
    }

    // The file a CUE sheet's FILE name means among the files beside it: the exact name, else the
    // only one that matches ignoring case (CUE sheets made on Windows often differ in case).
    // null if none, or several, match.
    fun <T> beside(name: String, files: List<Pair<String, T>>): T? {
        // shortcut: only files beside the CUE sheet, as Redump's are; walk folders if a dump needs it.
        if ('/' in name) return null
        files.firstOrNull { it.first == name }?.let { return it.second }
        return files.filter { it.first.equals(name, ignoreCase = true) }.singleOrNull()?.second
    }
}
