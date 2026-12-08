package io.github.priyanshu643.sandesh

import android.content.ActivityNotFoundException
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.ParcelFileDescriptor
import android.provider.DocumentsContract
import android.provider.OpenableColumns
import android.webkit.MimeTypeMap
import androidx.core.content.FileProvider
import io.github.priyanshu643.sandesh.core.Entry
import io.github.priyanshu643.sandesh.core.Source
import io.github.priyanshu643.sandesh.core.Wire
import java.io.File
import java.io.InputStream

// A file picked on this phone (from Files, Photos, or another app's share),
// opened again at any byte while the offer stands.
class UriSource(private val context: Context, val uri: Uri, override val name: String, private val known: Long?) : Source {
    override fun size(): Long? = runCatching {
        context.contentResolver.openFileDescriptor(uri, "r")?.use { it.statSize.takeIf { s -> s >= 0 } }
    }.getOrNull() ?: known

    override fun open(offset: Long): InputStream {
        val fd = context.contentResolver.openFileDescriptor(uri, "r") ?: error("Can't open $name")
        val stream = ParcelFileDescriptor.AutoCloseInputStream(fd)
        if (offset > 0) {
            runCatching { stream.channel.position(offset) }.onFailure {
                var left = offset
                while (left > 0) {
                    val skipped = stream.skip(left)
                    if (skipped <= 0) error("Can't read $name")
                    left -= skipped
                }
            }
        }
        return stream
    }
}

object Picked {
    // What's being offered: one entry per file, with folders walked, and
    // each top-level name made unique.
    fun manifest(context: Context, uris: List<Uri>, folder: Boolean): Pair<List<Entry>, List<Source>> {
        val found = ArrayList<Pair<Entry, Source>>()
        val tops = HashSet<String>()
        fun unique(name: String): String {
            var top = name.ifEmpty { "Shared" }.replace('/', '_')
            val base = top
            var n = 2
            while (top in tops) top = "$base (${n++})"
            tops.add(top)
            return top
        }
        for (uri in uris) {
            if (folder) {
                val rootId = DocumentsContract.getTreeDocumentId(uri)
                val rootName = query(context, DocumentsContract.buildDocumentUriUsingTree(uri, rootId))?.first ?: "Folder"
                val top = unique(rootName)
                walk(context, uri, rootId, top, found)
            } else {
                val (name, size) = query(context, uri) ?: error("Can't read ${uri.lastPathSegment ?: "that file"}")
                val top = unique(name)
                val source = UriSource(context, uri, name, size)
                val actual = source.size() ?: error("Can't read $name")
                found.add(Entry(top, actual) to source)
            }
            if (found.size > Wire.MAX_FILES) error("That's too many files. Zip the folder and send the zip.")
        }
        if (found.isEmpty()) error("There are no files to send in that selection")
        found.sortBy { it.first.p }
        return found.map { it.first } to found.map { it.second }
    }

    private fun walk(context: Context, tree: Uri, documentId: String, path: String, found: MutableList<Pair<Entry, Source>>) {
        val children = DocumentsContract.buildChildDocumentsUriUsingTree(tree, documentId)
        val columns = arrayOf(
            DocumentsContract.Document.COLUMN_DOCUMENT_ID,
            DocumentsContract.Document.COLUMN_DISPLAY_NAME,
            DocumentsContract.Document.COLUMN_MIME_TYPE,
            DocumentsContract.Document.COLUMN_SIZE,
        )
        context.contentResolver.query(children, columns, null, null, null)?.use { c ->
            while (c.moveToNext()) {
                val id = c.getString(0) ?: continue
                val name = (c.getString(1) ?: continue).replace('/', '_')
                if (name == "." || name == "..") continue
                val mime = c.getString(2) ?: ""
                if (mime == DocumentsContract.Document.MIME_TYPE_DIR) {
                    walk(context, tree, id, "$path/$name", found)
                } else {
                    val size = if (c.isNull(3)) null else c.getLong(3)
                    val uri = DocumentsContract.buildDocumentUriUsingTree(tree, id)
                    found.add(Entry("$path/$name", size ?: 0) to UriSource(context, uri, name, size))
                }
                if (found.size > Wire.MAX_FILES) error("That's too many files. Zip the folder and send the zip.")
            }
        }
    }

    private fun query(context: Context, uri: Uri): Pair<String, Long?>? = runCatching {
        context.contentResolver.query(uri, arrayOf(OpenableColumns.DISPLAY_NAME, OpenableColumns.SIZE), null, null, null)?.use { c ->
            if (!c.moveToFirst()) return@use null
            val name = c.getString(0) ?: uri.lastPathSegment ?: "file"
            val size = if (c.isNull(1)) null else c.getLong(1)
            name to size
        }
    }.getOrNull()

    // Opens a received file in whatever app handles it, or the folder it's in.
    fun open(context: Context, file: File) {
        try {
            if (file.isDirectory) {
                val first = file.walkTopDown().firstOrNull { it.isFile && !it.name.endsWith(".part") }
                if (first == null) {
                    openDownloads(context)
                    return
                }
                view(context, first)
            } else {
                view(context, file)
            }
        } catch (_: Exception) {
            openDownloads(context)
        }
    }

    private fun view(context: Context, file: File) {
        val uri = FileProvider.getUriForFile(context, context.packageName + ".files", file)
        val type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(file.extension.lowercase()) ?: "*/*"
        val intent = Intent(Intent.ACTION_VIEW).setDataAndType(uri, type)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_ACTIVITY_NEW_TASK)
        context.startActivity(Intent.createChooser(intent, file.name).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
    }

    fun share(context: Context, file: File) {
        val target = if (file.isDirectory) file.walkTopDown().firstOrNull { it.isFile } ?: return else file
        val uri = FileProvider.getUriForFile(context, context.packageName + ".files", target)
        val type = MimeTypeMap.getSingleton().getMimeTypeFromExtension(target.extension.lowercase()) ?: "*/*"
        val intent = Intent(Intent.ACTION_SEND).setType(type).putExtra(Intent.EXTRA_STREAM, uri)
            .addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION)
        context.startActivity(Intent.createChooser(intent, target.name).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK))
    }

    fun openDownloads(context: Context) {
        val intent = Intent(android.app.DownloadManager.ACTION_VIEW_DOWNLOADS).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK)
        try {
            context.startActivity(intent)
        } catch (_: ActivityNotFoundException) {
        }
    }
}
