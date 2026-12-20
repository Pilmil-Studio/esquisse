@file:OptIn(kotlinx.cinterop.ExperimentalForeignApi::class, kotlinx.cinterop.BetaInteropApi::class)

package fr.pilmil.esquisse.platform

import kotlinx.cinterop.addressOf
import kotlinx.cinterop.usePinned
import platform.Foundation.NSData
import platform.Foundation.NSDocumentDirectory
import platform.Foundation.NSFileManager
import platform.Foundation.NSSearchPathForDirectoriesInDomains
import platform.Foundation.NSString
import platform.Foundation.NSURL
import platform.Foundation.NSUTF8StringEncoding
import platform.Foundation.NSUserDomainMask
import platform.Foundation.create
import platform.Foundation.dataWithBytes
import platform.Foundation.dataWithContentsOfFile
import platform.Foundation.stringWithContentsOfFile
import platform.Foundation.writeToFile
import platform.posix.memcpy

/**
 * Accès au système de fichiers iOS / iPadOS via `NSFileManager`, limité au bac à sable local de l'application.
 */
object PlatformFs {
    private val fm: NSFileManager get() = NSFileManager.defaultManager

    fun documentsDir(): String {
        val paths = NSSearchPathForDirectoriesInDomains(NSDocumentDirectory, NSUserDomainMask, true)
        return (paths.firstOrNull() as? String) ?: ""
    }

    fun exists(path: String): Boolean = fm.fileExistsAtPath(path)

    fun ensureDir(path: String): Boolean {
        if (exists(path)) return true
        return fm.createDirectoryAtPath(path, withIntermediateDirectories = true, attributes = null, error = null)
    }

    fun listEntries(dirPath: String): List<String> {
        val items = fm.contentsOfDirectoryAtPath(dirPath, error = null) ?: return emptyList()
        return items.mapNotNull { it as? String }
    }

    fun readText(path: String): String? =
        NSString.stringWithContentsOfFile(path, encoding = NSUTF8StringEncoding, error = null)

    fun writeText(path: String, content: String): Boolean {
        val ns = NSString.create(string = content)
        return ns.writeToFile(path, atomically = true, encoding = NSUTF8StringEncoding, error = null)
    }

    fun readBytes(path: String): ByteArray? {
        val data = NSData.dataWithContentsOfFile(path) ?: return null
        val len = data.length.toInt()
        if (len == 0) return ByteArray(0)
        val out = ByteArray(len)
        out.usePinned { pinned ->
            memcpy(pinned.addressOf(0), data.bytes, data.length)
        }
        return out
    }

    fun writeBytes(path: String, bytes: ByteArray): Boolean {
        val data = if (bytes.isEmpty()) {
            NSData()
        } else {
            bytes.usePinned { pinned ->
                NSData.dataWithBytes(pinned.addressOf(0), bytes.size.toULong())
            }
        }
        return data.writeToFile(path, atomically = true)
    }

    fun delete(path: String): Boolean = fm.removeItemAtPath(path, error = null)

    fun fileUrl(path: String): NSURL = NSURL.fileURLWithPath(path)
}
