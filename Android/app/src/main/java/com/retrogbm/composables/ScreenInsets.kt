package com.retrogbm.composables

import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.displayCutout
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.systemBars
import androidx.compose.foundation.layout.union
import androidx.compose.runtime.Composable

// From Android 15 the app draws behind the system bars and the camera cutout. Scaffold and
// TopAppBar only keep clear of the system bars by default, so each screen passes these instead
val screenInsets: WindowInsets
    @Composable get() = WindowInsets.systemBars.union(WindowInsets.displayCutout)

val topBarInsets: WindowInsets
    @Composable get() = screenInsets.only(WindowInsetsSides.Top + WindowInsetsSides.Horizontal)
