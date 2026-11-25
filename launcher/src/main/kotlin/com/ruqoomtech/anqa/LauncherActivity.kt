package com.ruqoomtech.anqa

import android.app.Activity
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.provider.OpenableColumns
import android.text.BidiFormatter
import android.text.format.Formatter
import android.util.Log
import android.view.View
import android.view.WindowManager
import android.widget.Button
import android.widget.ProgressBar
import android.widget.TextView
import java.io.File
import java.io.FileNotFoundException
import java.util.concurrent.atomic.AtomicBoolean

// The app's first screen (#46): import a file through the system picker into
// filesDir/imports, and start the test runtime (MainActivity).
class LauncherActivity : Activity() {
    private lateinit var importButton: Button
    private lateinit var progressRow: View
    private lateinit var progress: ProgressBar
    private lateinit var status: TextView
    private var cancel: AtomicBoolean? = null  // set while a copy runs

    private val importsDir get() = File(filesDir, "imports")

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContentView(R.layout.launcher)
        importButton = findViewById(R.id.import_file)
        progressRow = findViewById(R.id.progress_row)
        progress = findViewById(R.id.progress)
        status = findViewById(R.id.status)
        importButton.setOnClickListener {
            val pick = Intent(Intent.ACTION_OPEN_DOCUMENT).addCategory(Intent.CATEGORY_OPENABLE).setType("*/*")
            startActivityForResult(pick, PICK)
        }
        findViewById<Button>(R.id.import_cancel).setOnClickListener { cancel?.set(true) }
        findViewById<Button>(R.id.start_test).setOnClickListener { startActivity(Intent(this, MainActivity::class.java)) }
        ImportCopy.sweepStale(importsDir)  // a copy the process died in
    }

    // shortcut: the copy dies with the activity (back, or the system closing it); a foreground
    // service would survive it. Upgrade in Phase 3 with the real import flow.
    override fun onDestroy() {
        cancel?.set(true)
        super.onDestroy()
    }

    override fun onActivityResult(requestCode: Int, resultCode: Int, data: Intent?) {
        val uri = data?.data
        if (requestCode == PICK && resultCode == RESULT_OK && uri != null) startCopy(uri)
    }

    private fun startCopy(uri: Uri) {
        val stop = AtomicBoolean(false)
        cancel = stop
        setBusy(true)
        status.text = ""
        Thread {
            val message = try {
                copy(uri, stop)
            } catch (e: ImportCopy.Cancelled) {
                getString(R.string.import_cancelled)
            } catch (e: ImportCopy.NotEnoughSpace) {
                getString(R.string.import_no_space, Formatter.formatShortFileSize(this, e.needed))
            } catch (e: Exception) {  // the provider's failures: IO, security, a bad URI
                Log.w("anqa", "import failed", e)
                getString(R.string.import_failed)
            }
            runOnUiThread {
                status.text = message
                setBusy(false)
                cancel = null
            }
        }.start()
    }

    // Runs on the copy thread; returns the status line for success.
    private fun copy(uri: Uri, stop: AtomicBoolean): String {
        var name: String? = null
        var size = -1L
        contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)?.use {
            if (it.moveToFirst()) {
                name = it.getString(0)
                // 0 as unknown too: some providers report it when they don't know, and the copy
                // fails a stream that doesn't match a known size.
                if (!it.isNull(1)) size = it.getLong(1).takeIf { s -> s > 0 } ?: -1
            }
        }
        val bidi = BidiFormatter.getInstance()
        val shown = bidi.unicodeWrap(name ?: ImportCopy.safeName(null))
        var shownStep = -1L
        fun show(copied: Long) {
            // Whole percents, or every 16 MiB when the size is unknown.
            val step = if (size > 0) copied * 100 / size else copied shr 24
            if (step == shownStep) return
            shownStep = step
            val text = if (size > 0) getString(R.string.import_copying, shown, step.toInt())
                else getString(R.string.import_copying_bytes, shown, Formatter.formatShortFileSize(this, copied))
            runOnUiThread {
                progress.isIndeterminate = size <= 0
                progress.progress = step.toInt()
                status.text = text
            }
        }
        show(0)
        val input = contentResolver.openInputStream(uri) ?: throw FileNotFoundException("$uri")
        val file = input.use { ImportCopy.copy(importsDir, name, size, it, stop, filesDir.usableSpace, ::show) }
        return getString(R.string.import_done, bidi.unicodeWrap(file.name))
    }

    private fun setBusy(busy: Boolean) {
        importButton.isEnabled = !busy
        progressRow.visibility = if (busy) View.VISIBLE else View.GONE
        if (busy) window.addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
        else window.clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON)
    }

    private companion object {
        const val PICK = 1
    }
}
