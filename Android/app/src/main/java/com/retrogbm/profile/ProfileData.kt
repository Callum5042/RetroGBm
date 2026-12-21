package com.retrogbm.profile

import java.util.Date

data class ProfileCheatCode(
    var name: String,
    var code: String
)

data class ProfileGameData(
    var name: String,
    var fileName: String,
    var checksum: String,
    var lastPlayed: Date?,
    var totalPlayTimeMinutes: Int,
    var cheats: MutableList<ProfileCheatCode>? = mutableListOf(),
    // Older profiles don't have it, so Gson leaves it false
    var favourite: Boolean = false
)

// Shared between devices, so it only holds play stats and cheats. Device settings are in SharedPreferences
data class ProfileData(
    val gameData: MutableList<ProfileGameData> = mutableListOf()
)
