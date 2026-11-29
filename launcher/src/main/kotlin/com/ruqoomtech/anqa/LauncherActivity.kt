package com.ruqoomtech.anqa

import android.app.Activity
import android.app.AlertDialog
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.provider.DocumentsContract
import android.text.BidiFormatter
import android.util.Log
import android.widget.Button
import android.widget.TextView

// The app's first screen (#46, #110): choose the folder where the user keeps their games and
// BIOS file, read in place and never copied (ADR 0019), zipped games inside their zip (ADR
// 0020); the game and BIOS in it are taken when there is one of each, or chosen from a list.
// Then play, or start the test runtime.
class LauncherActivity : Activity() {
    private lateinit var status: TextView
    private lateinit var chooseGame: Button
    private lateinit var chooseBios: Button
    private lateinit var play: Button
    private val notes = LinkedHashSet<String>()  // a lost or refused choice, shown until the next pick
    private val bidi = BidiFormatter.getInstance()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.launcher)
        status = findViewById(R.id.status)
        chooseGame = findViewById(R.id.choose_game)
        chooseBios = findViewById(R.id.choose_bios)
        play = findViewById(R.id.play)
        findViewById<Button>(R.id.choose_folder).setOnClickListener {
            notes.clear()
            val flags = Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION
            startActivityForResult(Intent(Intent.ACTION_OPEN_DOCUMENT_TREE).addFlags(flags), PICK_FOLDER)
        }
        chooseGame.setOnClickListener { offer(R.string.choose_game, DumpNames.Library::games) { chooseDisc(it) } }
        chooseBios.setOnClickListener { offer(R.string.choose_bios, DumpNames.Library::bioses, ::chooseBios) }
        play.setOnClickListener { startActivity(Intent(this, MainActivity::class.java).putExtra("runtime", "ps1")) }
        findViewById<Button>(R.id.start_test).setOnClickListener { startActivity(Intent(this, MainActivity::class.java)) }
    }

    override fun onResume() {
        super.onResume()
        refresh()
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        val tree = data?.data
        if (requestCode != PICK_FOLDER || resultCode != RESULT_OK || tree == null) return
        try {
            contentResolver.takePersistableUriPermission(tree, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            DumpFiles.setFolder(this, tree)
        } catch (e: Exception) {  // a provider that gives no lasting grant
            Log.w("anqa", "games folder refused", e)
            notes += getString(R.string.choice_failed)
        }
        // onResume's refresh comes next and takes the folder's only game and BIOS, if so.
    }

    // A zip is a game only if it holds a CUE sheet; false, with a note, if not.
    private fun chooseDisc(f: DumpNames.Found): Boolean {
        val tree = DumpFiles.folder(this) ?: return false
        var cue: String? = null
        if (DumpNames.isZip(f.name)) {
            cue = try {
                DumpFiles.zipCue(this, tree, f.id)
            } catch (e: Exception) {  // not a zip the host reads, or it no longer opens
                Log.w("anqa", "zip refused", e)
                null
            }
            if (cue == null) {
                notes += getString(R.string.no_game_in_zip, bidi.unicodeWrap(f.name))
                return false
            }
        }
        DumpFiles.set(this, mapOf(DumpFiles.KEY_DISC to f.id, DumpFiles.KEY_DISC_DIR to f.dirId, DumpFiles.KEY_DISC_CUE to cue))
        return true
    }

    private fun chooseBios(f: DumpNames.Found) = DumpFiles.set(this, mapOf(DumpFiles.KEY_BIOS to f.id))

    // Scans the folder again (the user may have added files) and lets the user choose one.
    private fun offer(title: Int, items: (DumpNames.Library) -> List<DumpNames.Found>, choose: (DumpNames.Found) -> Unit) {
        notes.clear()
        val tree = DumpFiles.folder(this) ?: return
        val found = try {
            items(DumpFiles.scan(this, tree))
        } catch (e: Exception) {
            Log.w("anqa", "games folder scan failed", e)
            emptyList()
        }
        if (found.isEmpty()) {
            refresh()
            return
        }
        AlertDialog.Builder(this)
            .setTitle(title)
            .setItems(found.map { bidi.unicodeWrap(it.name) }.toTypedArray()) { _, i ->
                choose(found[i])
                refresh()
            }
            .show()
    }

    private fun refresh() {
        var tree = DumpFiles.folder(this)
        val folderName = tree?.let { DumpFiles.name(this, it, DocumentsContract.getTreeDocumentId(it)) }
        if (tree != null && folderName == null) {
            DumpFiles.setFolder(this, null)
            notes += getString(R.string.folder_lost)
            tree = null
        }
        val lines = mutableListOf<String>()
        var biosName: String? = null
        if (tree == null) {
            lines += getString(R.string.no_folder)
        } else {
            lines += getString(R.string.folder_chosen, bidi.unicodeWrap(folderName))
            biosName = chosen(tree, listOf(DumpFiles.KEY_BIOS), R.string.bios_lost)
            var gameName = chosen(tree, DumpFiles.DISC_KEYS, R.string.disc_lost)
            var lib: DumpNames.Library? = null
            if (biosName == null || gameName == null) {
                lib = try {
                    DumpFiles.scan(this, tree)
                } catch (e: Exception) {  // the provider fails the listing: don't say the files are missing
                    Log.w("anqa", "games folder scan failed", e)
                    notes += getString(R.string.folder_lost)
                    null
                }
            }
            if (biosName == null && lib?.bioses?.size == 1) {
                chooseBios(lib.bioses[0])
                biosName = lib.bioses[0].name
            }
            if (gameName == null && lib?.games?.size == 1 && chooseDisc(lib.games[0])) gameName = lib.games[0].name
            val scanned = lib != null || (biosName != null && gameName != null)
            lines += when {
                biosName != null -> getString(R.string.bios_chosen, bidi.unicodeWrap(biosName))
                !scanned -> getString(R.string.no_bios_chosen)
                lib?.bioses.isNullOrEmpty() -> getString(R.string.no_bios)
                else -> getString(R.string.several_bios)
            }
            lines += when {
                gameName != null -> getString(R.string.disc_chosen, bidi.unicodeWrap(gameName))
                !scanned -> getString(R.string.no_game_chosen)
                lib?.games.isNullOrEmpty() -> getString(R.string.no_games)
                else -> getString(R.string.several_games)
            }
        }
        status.text = (lines + notes).joinToString("\n")
        chooseGame.isEnabled = tree != null
        chooseBios.isEnabled = tree != null
        play.isEnabled = biosName != null
    }

    // The chosen document's name (keys[0]); a choice no longer in the folder is forgotten, with
    // the keys that go with it, and a note.
    private fun chosen(tree: Uri, keys: List<String>, lost: Int): String? {
        val id = DumpFiles.get(this, keys[0]) ?: return null
        val name = DumpFiles.name(this, tree, id)
        if (name == null) {
            DumpFiles.set(this, keys.associateWith { null })
            notes += getString(lost)
        }
        return name
    }

    private companion object {
        const val PICK_FOLDER = 1
    }
}
