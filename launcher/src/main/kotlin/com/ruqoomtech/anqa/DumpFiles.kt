package com.ruqoomtech.anqa

import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.DocumentsContract.Document
import android.system.Os
import android.util.Log
import java.io.FileNotFoundException

// The user's games folder, read where it lives through the Storage Access Framework, never
// copied (ADR 0019). The launcher keeps a lasting read grant on the folder and remembers the
// chosen game and BIOS file in it; the native host opens the runtime's imports through open().
// A zipped game is read inside its zip, never extracted (ADR 0020).
object DumpFiles {
    // SharedPreferences keys: the folder (a tree URI), and document ids inside it.
    const val KEY_FOLDER = "folder"
    const val KEY_BIOS = "bios"
    const val KEY_DISC = "disc"
    const val KEY_DISC_DIR = "disc_dir"  // the folder the CUE sheet is in, where its BINs are
    const val KEY_DISC_CUE = "disc_cue"  // a zipped game (KEY_DISC is the zip): its CUE sheet in it
    val DISC_KEYS = listOf(KEY_DISC, KEY_DISC_DIR, KEY_DISC_CUE)

    // phal.h's codes.
    private const val ERR_NOT_FOUND = -2L
    private const val ERR_DENIED = -3L
    private const val ERR_IO = -4L
    private const val ERR_STATE = -7L
    // anqa_host.h's ANQA_FILE_*.
    private const val FILE_WHOLE = 0L
    private const val FILE_STORED = 1L
    private const val FILE_DEFLATED = 2L

    @Volatile private var app: Context? = null

    fun init(c: Context) {
        app = c.applicationContext
    }

    private fun prefs(c: Context) = c.getSharedPreferences("dump", Context.MODE_PRIVATE)

    fun folder(c: Context) = prefs(c).getString(KEY_FOLDER, null)?.let(Uri::parse)

    fun get(c: Context, key: String): String? = prefs(c).getString(key, null)

    fun set(c: Context, values: Map<String, String?>) {
        val edit = prefs(c).edit()
        for ((k, v) in values) edit.putString(k, v)
        edit.apply()
    }

    // A new folder (or none): the old folder's grant is released (the system keeps a limited
    // number) and the choices in it are forgotten.
    fun setFolder(c: Context, tree: Uri?) {
        val old = folder(c)
        if (old != null && old != tree) {
            try {
                c.contentResolver.releasePersistableUriPermission(old, Intent.FLAG_GRANT_READ_URI_PERMISSION)
            } catch (e: SecurityException) {
                // already gone
            }
        }
        set(c, mapOf(KEY_FOLDER to tree?.toString(), KEY_BIOS to null) + DISC_KEYS.associateWith { null })
    }

    // The entries of folder `dirId` inside the tree.
    fun list(c: Context, tree: Uri, dirId: String): List<DumpNames.Entry> {
        val columns = arrayOf(Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE)
        val out = mutableListOf<DumpNames.Entry>()
        c.contentResolver.query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, dirId), columns, null, null, null)?.use {
            while (it.moveToNext()) {
                val id = it.getString(0) ?: continue
                val name = it.getString(1) ?: continue
                out += DumpNames.Entry(name, id, it.getString(2) == Document.MIME_TYPE_DIR, if (it.isNull(3)) -1 else it.getLong(3))
            }
        }
        return out
    }

    // shortcut: runs on the caller's thread, fine for a folder of a few dozen games; a large
    // library wants a background scan.
    fun scan(c: Context, tree: Uri): DumpNames.Library {
        val root = DocumentsContract.getTreeDocumentId(tree)
        return DumpNames.scan(root, list(c, tree, root)) { list(c, tree, it) }
    }

    // A document's display name, or null if it no longer opens (the grant is gone, or the file
    // was moved or deleted).
    fun name(c: Context, tree: Uri, id: String): String? = try {
        c.contentResolver.query(DocumentsContract.buildDocumentUriUsingTree(tree, id), arrayOf(Document.COLUMN_DISPLAY_NAME), null, null, null)?.use {
            if (it.moveToFirst()) it.getString(0) else null
        }
    } catch (e: Exception) {  // SecurityException, FileNotFoundException, a provider's own
        Log.w("anqa", "games folder: $id no longer opens", e)
        null
    }

    private fun reader(pfd: ParcelFileDescriptor) = { pos: Long, buf: ByteArray ->
        var done = 0
        while (done < buf.size) {
            val n = Os.pread(pfd.fileDescriptor, buf, done, buf.size - done, pos + done)
            if (n <= 0) break
            done += n
        }
        done
    }

    // A zip's CUE sheet: the first by name, or null if it holds none. Throws if it isn't a zip
    // the host can read.
    fun zipCue(c: Context, tree: Uri, id: String): String? =
        c.contentResolver.openFileDescriptor(DocumentsContract.buildDocumentUriUsingTree(tree, id), "r")?.use { pfd ->
            ZipIndex.entries(pfd.statSize, reader(pfd)).map { it.name }.filter(DumpNames::isCue).minOrNull()
        }

    // Called by the native host (host/android/main.cpp) from any thread, for an imports path
    // (UTF-8): an anqa_root_file as {fd, kind, offset, packed size, size}, the caller then owning
    // the fd; or {phal error code} alone.
    @JvmStatic
    fun open(path: ByteArray): LongArray {
        val c = app ?: return longArrayOf(ERR_STATE)
        val tree = folder(c) ?: return longArrayOf(ERR_NOT_FOUND)
        val name = String(path, Charsets.UTF_8)
        return try {
            val cue = get(c, KEY_DISC_CUE)
            if (cue != null && name != DumpNames.BIOS) return openInZip(c, tree, name, cue)
            val id = when (name) {
                DumpNames.BIOS -> get(c, KEY_BIOS)
                DumpNames.DISC -> get(c, KEY_DISC)
                else -> get(c, KEY_DISC_DIR)?.let { dir ->
                    DumpNames.beside(name, list(c, tree, dir).filter { !it.isDir }.map { it.name to it.id })
                }
            } ?: return longArrayOf(ERR_NOT_FOUND)
            val pfd = c.contentResolver.openFileDescriptor(DocumentsContract.buildDocumentUriUsingTree(tree, id), "r")
                ?: return longArrayOf(ERR_NOT_FOUND)
            pfd.use { longArrayOf(it.detachFd().toLong(), FILE_WHOLE, 0, 0, 0) }
        } catch (e: FileNotFoundException) {
            longArrayOf(ERR_NOT_FOUND)
        } catch (e: SecurityException) {  // the grant is gone
            Log.w("anqa", "imports: no access to $name", e)
            longArrayOf(ERR_DENIED)
        } catch (e: Exception) {  // a damaged zip, the provider's own failures
            Log.w("anqa", "imports: can't open $name", e)
            longArrayOf(ERR_IO)
        }
    }

    // The CUE sheet, or a file beside it, inside the chosen zip.
    private fun openInZip(c: Context, tree: Uri, name: String, cue: String): LongArray {
        val id = get(c, KEY_DISC) ?: return longArrayOf(ERR_NOT_FOUND)
        val pfd = c.contentResolver.openFileDescriptor(DocumentsContract.buildDocumentUriUsingTree(tree, id), "r")
            ?: return longArrayOf(ERR_NOT_FOUND)
        pfd.use {
            val read = reader(pfd)
            val entries = ZipIndex.entries(pfd.statSize, read)
            val e = if (name == DumpNames.DISC) entries.firstOrNull { it.name == cue }
                else DumpNames.beside(name, ZipIndex.beside(cue, entries))
            if (e == null) return longArrayOf(ERR_NOT_FOUND)
            val at = ZipIndex.dataOffset(e, read)
            val kind = if (e.method == ZipIndex.STORED) FILE_STORED else FILE_DEFLATED
            return longArrayOf(pfd.detachFd().toLong(), kind, at, e.packedSize, e.size)
        }
    }
}
