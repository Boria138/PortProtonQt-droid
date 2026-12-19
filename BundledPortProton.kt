package com.droiddeck.launcher.runtime

import android.content.Context
import java.io.File

internal object BundledPortProton {
    private const val NAME = "PortProtonQt"
    private const val ASSET = "portprotonqt/PortProtonQt.AppImage"
    private const val MARKER = "portprotonqt-bundle"

    // The AppImage is cached across APK upgrades. Refresh the Quest integration
    // independently, including when the image revision has not changed.
    private fun withControllers(context: Context, item: AppImageManager.Item): AppImageManager.Item {
        if (!com.droiddeck.launcher.session.QuestExperimental.isSupported()) return item
        runCatching {
            val root = File(AppImageManager.dir(context, item.id), "app")
            val scripts = listOf("share", "usr/share").map { File(root, "$it/portproton/scripts") }
                .first { File(it, "functions_helper").isFile }
            val helper = File(scripts, "functions_helper")
            val anchor = "    pw_save_session_env ||"
            val hook = """    source "${'$'}PORT_SCRIPTS_PATH/quest-pad/launch.sh" || print_warning "Quest controller setup unavailable"""".trimEnd()
            val original = helper.readText()
            check(anchor in original || hook in original)
            fun replace(target: File, bytes: ByteArray) {
                if (target.isFile && target.readBytes().contentEquals(bytes)) return
                target.parentFile!!.mkdirs()
                val tmp = File.createTempFile("pad", ".tmp", target.parentFile)
                try {
                    tmp.writeBytes(bytes)
                    if (target.canExecute()) tmp.setExecutable(true)
                    check(tmp.renameTo(target))
                } finally {
                    tmp.delete()
                }
            }
            val assets = context.assets
            for (arch in listOf("arm64x", "i386")) {
                val files = assets.list("quest-pad/$arch").orEmpty().filter { it.endsWith(".dll") }
                check(files.size == 6)
                for (file in files) {
                    val path = "quest-pad/$arch/$file"
                    replace(File(scripts, path), assets.open(path).use { it.readBytes() })
                }
            }
            val path = "quest-pad/launch.sh"
            replace(File(scripts, path), assets.open(path).use { it.readBytes() })
            if (hook !in original) replace(helper, original.replaceFirst(anchor, "$hook\n$anchor").toByteArray())
            android.util.Log.i("QuestPad", "Wine controller support prepared")
        }.onFailure { android.util.Log.w("QuestPad", "Keeping standard Wine controller support", it) }
        return item
    }

    @Synchronized
    fun prepare(context: Context, onProgress: (String) -> Unit): AppImageManager.Item {
        val revision = context.assets.open("$ASSET.sha256").bufferedReader().use { it.readText().trim() }
        fun marker(item: AppImageManager.Item) = File(AppImageManager.dir(context, item.id), MARKER)
        val current = AppImageManager.list(context).firstOrNull { marker(it).isFile }
        if (current != null && marker(current).readText() == revision) return withControllers(context, current)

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
            return withControllers(context, AppImageManager.list(context).first { marker(it).isFile && marker(it).readText() == revision })
        } finally {
            work.deleteRecursively()
        }
    }
}
