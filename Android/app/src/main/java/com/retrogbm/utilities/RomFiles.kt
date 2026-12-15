package com.retrogbm.utilities

import android.content.Context
import android.net.Uri
import android.provider.OpenableColumns
import android.widget.Toast
import com.retrogbm.FeatureFlags
import java.io.File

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

// False, after telling the user why, when this build can't play the ROM
fun canPlayRom(context: Context, uri: Uri): Boolean {
    val fileName = getFileName(context, uri) ?: return true
    if (isGbaFile(fileName) && !FeatureFlags.GameBoyAdvance) {
        Toast.makeText(context, "Game Boy Advance games can't be played yet.", Toast.LENGTH_LONG).show()
        return false
    }

    return true
}
