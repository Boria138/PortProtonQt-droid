package com.droiddeck.launcher.runtime

import android.content.Context
import java.io.File

internal object BundledPortProton {
    private const val NAME = "PortProtonQt"
    private const val ASSET = "portprotonqt/PortProtonQt.AppImage"
    private const val MARKER = "portprotonqt-bundle"

    @Synchronized
    fun prepare(context: Context, onProgress: (String) -> Unit): AppImageManager.Item {
        val revision = context.assets.open("$ASSET.sha256").bufferedReader().use { it.readText().trim() }
        fun marker(item: AppImageManager.Item) = File(AppImageManager.dir(context, item.id), MARKER)
        val current = AppImageManager.list(context).firstOrNull { marker(it).isFile }
        if (current != null && marker(current).readText() == revision) return current

        val work = java.nio.file.Files.createTempDirectory(context.cacheDir.toPath(), "ppqt-").toFile()
        try {
            val image = File(work, "$NAME.AppImage")
            context.assets.open(ASSET).use { input -> image.outputStream().use { input.copyTo(it) } }
            val meta = mapOf(MARKER to revision)
            val error = if (current == null) {
                AppImageManager.import(context, image, NAME, null, meta, onProgress)
            } else {
                AppImageManager.replace(context, current.id, image, meta, onProgress)
            }
            check(error == null) { error.orEmpty() }
            return AppImageManager.list(context).first { marker(it).isFile && marker(it).readText() == revision }
        } finally {
            work.deleteRecursively()
        }
    }
}
