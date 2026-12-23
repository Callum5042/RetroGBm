package com.retrogbm.utilities

import android.content.Context
import androidx.core.content.edit
import kotlin.math.roundToInt

private const val PreferencesName = "retrogbm_settings_prefs"
private const val SpeedKey = "emulation_speed"

// How many times faster than normal the fast-forward button can go
val FastForwardSpeeds = 2..10

fun getFastForwardSpeed(context: Context): Int {
    return context.getSharedPreferences(PreferencesName, Context.MODE_PRIVATE)
        .getFloat(SpeedKey, 2.0f)
        .roundToInt()
        .coerceIn(FastForwardSpeeds)
}

fun setFastForwardSpeed(context: Context, speed: Int) {
    context.getSharedPreferences(PreferencesName, Context.MODE_PRIVATE).edit {
        putFloat(SpeedKey, speed.toFloat())
    }
}
