package com.retrogbm.utilities

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import android.util.Log
import androidx.appcompat.app.AlertDialog
import com.retrogbm.FeatureFlags
import com.retrogbm.models.Emulator
import java.io.ByteArrayOutputStream
import java.io.File
import java.io.IOException

fun isGbaFile(fileName: String): Boolean = fileName.endsWith(".gba", ignoreCase = true)

// The name of the file a Uri points to, or null when it can't be found
fun getFileName(context: Context, uri: Uri): String? {
    return when (uri.scheme) {
        "content" -> {
            context.contentResolver.query(uri, null, null, null, null)?.use { cursor ->
                val nameIndex = cursor.getColumnIndex(OpenableColumns.DISPLAY_NAME)
                if (nameIndex != -1 && cursor.moveToFirst()) {
                    cursor.getString(nameIndex)
                } else {
                    null
                }
            }
        }
        "file" -> {
            File(uri.path ?: return null).name
        }
        else -> null
    }
}

// The largest GBA cartridge. Game Boy ones are smaller
private const val MaxRomSize = 32 * 1024 * 1024
private const val MinGbaRomSize = 192

// False, after telling the user why, when this file can't be played
fun canPlayRom(context: Context, uri: Uri): Boolean {
    val fileName = getFileName(context, uri)
    val error = getRomError(context, uri, fileName) ?: return true

    AlertDialog.Builder(context)
        .setTitle(fileName ?: "Load ROM")
        .setMessage(error)
        .setPositiveButton("OK", null)
        .show()

    return false
}

private fun getRomError(context: Context, uri: Uri, fileName: String?): String? {
    if (fileName == null) {
        return "The file couldn't be found. Check that it still exists."
    }

    if (isGbaFile(fileName) && !FeatureFlags.GameBoyAdvance) {
        return "Game Boy Advance games can't be played yet."
    }

    val data = try {
        readRom(context, uri)
    } catch (e: Exception) {
        Log.w("RomFiles", "Could not read $uri", e)
        return "The file couldn't be read. Check that it still exists."
    }

    return when {
        data == null -> "This file is too big to be a game."
        !isGbaFile(fileName) -> Emulator.emulator.getGameBoyRomError(data)
        data.size < MinGbaRomSize -> "This file isn't a Game Boy Advance game."
        else -> null
    }
}

// The file's bytes, or null when it is larger than any game, as the file picker offers every file on the phone
fun readRom(context: Context, uri: Uri): ByteArray? {
    val input = context.contentResolver.openInputStream(uri) ?: throw IOException("Could not open $uri")
    val output = ByteArrayOutputStream()

    input.use { stream ->
        val buffer = ByteArray(64 * 1024)
        while (true) {
            val length = stream.read(buffer)
            if (length == -1) break

            output.write(buffer, 0, length)
            if (output.size() > MaxRomSize) return null
        }
    }

    return output.toByteArray()
}
