package com.droiddeck.launcher.runtime

import android.content.ContentValues
import android.content.Context
import android.net.Uri
import android.os.Build
import android.os.Environment
import android.provider.MediaStore
import android.util.Log
import com.droiddeck.launcher.core.Hashes
import java.io.File
import java.io.IOException
import java.nio.file.Files
import java.nio.file.StandardCopyOption

/** The verified distribution archive, not a backup of the mutable Linux rootfs. */
object RuntimeArchive {
    private const val TAG = "PortProtonQtRuntime"

    @JvmStatic
    fun keepDownload(context: Context, archive: File) {
        if (Build.VERSION.SDK_INT < Build.VERSION_CODES.Q) return
        val resolver = context.contentResolver
        val collection = MediaStore.Downloads.EXTERNAL_CONTENT_URI
        val folder = "${Environment.DIRECTORY_DOWNLOADS}/PortProtonQt/"
        var pending: Uri? = null
        try {
            val exists = resolver.query(collection, arrayOf(MediaStore.MediaColumns._ID),
                "${MediaStore.MediaColumns.DISPLAY_NAME} = ? AND ${MediaStore.MediaColumns.RELATIVE_PATH} = ?",
                arrayOf(archive.name, folder), null)?.use { it.moveToFirst() } == true
            if (exists) return
            val entry = resolver.insert(collection, ContentValues().apply {
                put(MediaStore.MediaColumns.DISPLAY_NAME, archive.name)
                put(MediaStore.MediaColumns.MIME_TYPE, "application/zstd")
                put(MediaStore.MediaColumns.RELATIVE_PATH, folder)
                put(MediaStore.MediaColumns.IS_PENDING, 1)
            }) ?: throw IOException("Could not create a file in Downloads")
            pending = entry
            val output = resolver.openOutputStream(entry) ?: throw IOException("Could not open the backup file")
            output.use { out -> archive.inputStream().use { it.copyTo(out) } }
            check(resolver.update(entry, ContentValues().apply { put(MediaStore.MediaColumns.IS_PENDING, 0) }, null, null) == 1)
            pending = null
        } catch (e: Exception) {
            pending?.let { runCatching { resolver.delete(it, null, null) } }
            Log.w(TAG, "Could not retain the runtime archive in Downloads", e)
        }
    }

    fun restore(context: Context, source: Uri, release: LinuxRuntimeInstaller.Release) {
        val archive = File(context.cacheDir, LinuxRuntimeInstaller.archiveName(release))
        val staged = File.createTempFile("ppqt-runtime-", ".part", context.cacheDir)
        try {
            val input = context.contentResolver.openInputStream(source) ?: throw IOException("Could not open the runtime archive")
            input.use { from -> staged.outputStream().use { from.copyTo(it) } }
            require(release.sha256.equals(Hashes.sha256(staged), ignoreCase = true)) {
                "The archive does not match the runtime version in the catalog (${release.version})."
            }
            Files.move(staged.toPath(), archive.toPath(), StandardCopyOption.REPLACE_EXISTING)
        } finally {
            staged.delete()
        }
    }
}
