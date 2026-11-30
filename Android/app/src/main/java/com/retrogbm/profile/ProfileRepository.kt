package com.retrogbm.profile

import android.util.Log
import com.google.gson.GsonBuilder
import com.google.gson.JsonParser
import com.google.gson.TypeAdapter
import com.google.gson.stream.JsonReader
import com.google.gson.stream.JsonToken
import com.google.gson.stream.JsonWriter
import java.io.File
import java.io.IOException
import java.text.ParseException
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale

class ProfileRepository {

    private val gson = GsonBuilder()
        .registerTypeAdapter(Date::class.java, LenientDateAdapter())
        .create()

    // Reads a blank or unreadable date as null (never played) instead of failing the whole profile.
    // Profiles from Windows can hold "lastPlayed": ""
    private class LenientDateAdapter : TypeAdapter<Date?>() {
        private val format = "yyyy-MM-dd'T'HH:mm:ss.SSSZ"

        override fun write(out: JsonWriter, value: Date?) {
            if (value == null) {
                out.nullValue()
            } else {
                out.value(SimpleDateFormat(format, Locale.US).format(value))
            }
        }

        override fun read(reader: JsonReader): Date? {
            if (reader.peek() == JsonToken.NULL) {
                reader.nextNull()
                return null
            }

            val text = reader.nextString()
            if (text.isBlank()) {
                return null
            }

            return try {
                SimpleDateFormat(format, Locale.US).parse(text)
            } catch (e: ParseException) {
                Log.w("ProfileRepository", "Ignoring unreadable date '$text'")
                null
            }
        }
    }

    fun loadProfileData(path: String): ProfileData {
        val file = File(path)

        // Reads the profile data, otherwise creates a new profile
        return if (file.exists()) {
            try {
                val json = file.readText()
                gson.fromJson(json, ProfileData::class.java)
            } catch (e: IOException) {
                Log.e("ProfileRepository", "Error reading profile from file", e)
                createNewProfile(file)
            } catch (e: Exception) {
                Log.e("ProfileRepository", "Error parsing profile JSON", e)
                throw e
            }
        } else {
            createNewProfile(file)
        }
    }

    fun saveProfileData(path: String, profile: ProfileData) {
        val file = File(path)

        if (file.exists()) {
            file.setReadable(true)
            file.setWritable(true)
        }

        try {
            val json = gson.toJson(profile)
            file.writeText(json)
        } catch (e: Exception) {
            Log.e("ProfileRepository", "Error writing profile to file", e)
            throw e
        }
    }

    // Older profiles kept the ROM folder under "options". Read it once so it can be moved into the settings
    fun loadLegacyRomDirectory(path: String): String? {
        val file = File(path)
        if (!file.exists()) {
            return null
        }

        return try {
            val root = JsonParser.parseString(file.readText())
            val options = if (root.isJsonObject) root.asJsonObject.get("options") else null
            val romDirectories = if (options != null && options.isJsonObject) options.asJsonObject.get("romDirectories") else null
            if (romDirectories != null && romDirectories.isJsonPrimitive) romDirectories.asString else null
        } catch (e: Exception) {
            Log.e("ProfileRepository", "Error reading the ROM directory from the profile", e)
            null
        }
    }

    private fun createNewProfile(file: File): ProfileData {
        val profile = ProfileData(
            gameData = mutableListOf()
        )

        try {
            // Create new file and write profile
            file.writeText(gson.toJson(profile))
            Log.i("ProfileRepository", "New profile created at ${file.absolutePath}}")
        } catch (e: IOException) {
            Log.e("ProfileRepository", "Error writing profile to file", e)
        }

        return profile
    }
}