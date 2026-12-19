package com.droiddeck.launcher.runtime

import android.content.ContentResolver
import android.content.Context
import android.net.Uri
import android.provider.DocumentsContract as Docs
import android.provider.DocumentsContract.Document as Doc
import android.webkit.MimeTypeMap
import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.nio.file.LinkOption.NOFOLLOW_LINKS
import java.nio.file.StandardCopyOption.ATOMIC_MOVE
import java.nio.file.StandardCopyOption.REPLACE_EXISTING

internal object PortProtonData {
    private const val MAX_DEPTH = 32

    private fun directory(context: Context, themes: Boolean): File {
        check(LinuxRuntime.isInstalled(context))
        var dir = LinuxRuntime.rootDir(context)
        for (name in listOf("root", ".local", "share", "PortProtonQt", if (themes) "themes" else "custom_data")) {
            dir = File(dir, name)
            if (!dir.mkdir() && !Files.isDirectory(dir.toPath(), NOFOLLOW_LINKS)) {
                throw IOException("Not a directory: $name")
            }
        }
        return dir
    }

    fun transfer(context: Context, tree: Uri, themes: Boolean, importing: Boolean) {
        val local = directory(context, themes)
        val resolver = context.contentResolver
        val selected = Docs.buildDocumentUriUsingTree(tree, Docs.getTreeDocumentId(tree))
        if (importing) {
            importFolder(resolver, selected, local, 0)
        } else {
            val output = create(resolver, selected, Doc.MIME_TYPE_DIR, local.name)
            try {
                exportFolder(resolver, local, output, 0)
            } catch (error: Exception) {
                runCatching { Docs.deleteDocument(resolver, output) }
                throw error
            }
        }
    }

    private data class Entry(val uri: Uri, val name: String, val directory: Boolean)

    private fun children(resolver: ContentResolver, parent: Uri): List<Entry> {
        val query = Docs.buildChildDocumentsUriUsingTree(parent, Docs.getDocumentId(parent))
        val columns = arrayOf(Doc.COLUMN_DOCUMENT_ID, Doc.COLUMN_DISPLAY_NAME, Doc.COLUMN_MIME_TYPE)
        val cursor = resolver.query(query, columns, null, null, null)
            ?: throw IOException("Cannot read selected folder")
        return cursor.use {
            val names = mutableSetOf<String>()
            buildList {
                while (cursor.moveToNext()) {
                    val name = cursor.getString(1)
                    if (name.isNullOrEmpty() || name == "." || name == ".." || '/' in name || '\u0000' in name || !names.add(name)) {
                        throw IOException("Invalid or duplicate filename: $name")
                    }
                    add(Entry(Docs.buildDocumentUriUsingTree(parent, cursor.getString(0)), name, cursor.getString(2) == Doc.MIME_TYPE_DIR))
                }
            }
        }
    }

    private fun importFolder(resolver: ContentResolver, source: Uri, target: File, depth: Int) {
        if (depth > MAX_DEPTH) throw IOException("Too many nested folders")
        for (entry in children(resolver, source)) {
            val file = File(target, entry.name)
            val path = file.toPath()
            if (entry.directory) {
                if (!file.mkdir() && !Files.isDirectory(path, NOFOLLOW_LINKS)) throw IOException("Not a directory: ${entry.name}")
                importFolder(resolver, entry.uri, file, depth + 1)
            } else {
                if (Files.exists(path, NOFOLLOW_LINKS) && !Files.isRegularFile(path, NOFOLLOW_LINKS)) {
                    throw IOException("Not a regular file: ${entry.name}")
                }
                val temp = Files.createTempFile(target.toPath(), ".ppqt-import-", ".tmp")
                try {
                    val input = resolver.openInputStream(entry.uri) ?: throw IOException("Cannot read ${entry.name}")
                    input.use { Files.copy(it, temp, REPLACE_EXISTING) }
                    Files.move(temp, path, ATOMIC_MOVE, REPLACE_EXISTING)
                } finally {
                    Files.deleteIfExists(temp)
                }
            }
        }
    }

    private fun exportFolder(resolver: ContentResolver, source: File, target: Uri, depth: Int) {
        if (depth > MAX_DEPTH) throw IOException("Too many nested folders")
        val files = source.listFiles() ?: throw IOException("Cannot read ${source.name}")
        for (file in files) {
            val path = file.toPath()
            if (Files.isDirectory(path, NOFOLLOW_LINKS)) {
                exportFolder(resolver, file, create(resolver, target, Doc.MIME_TYPE_DIR, file.name), depth + 1)
            } else if (Files.isRegularFile(path, NOFOLLOW_LINKS)) {
                val mime = MimeTypeMap.getSingleton().getMimeTypeFromExtension(file.extension.lowercase()) ?: "application/octet-stream"
                val document = create(resolver, target, mime, file.name)
                val output = resolver.openOutputStream(document) ?: throw IOException("Cannot write ${file.name}")
                output.use { Files.copy(path, it) }
            }
        }
    }

    private fun create(resolver: ContentResolver, parent: Uri, mime: String, name: String): Uri =
        Docs.createDocument(resolver, parent, mime, name) ?: throw IOException("Cannot create $name")
}
