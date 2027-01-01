package com.retrogbm

import androidx.compose.ui.test.assertIsDisplayed
import androidx.compose.ui.test.junit4.createAndroidComposeRule
import androidx.compose.ui.test.onNodeWithText
import androidx.compose.ui.test.performClick
import androidx.compose.ui.test.performScrollTo
import androidx.test.ext.junit.runners.AndroidJUnit4
import com.retrogbm.activities.OptionsActivity
import org.junit.Assert.assertEquals
import org.junit.Assert.assertTrue
import org.junit.Rule
import org.junit.Test
import org.junit.runner.RunWith

@RunWith(AndroidJUnit4::class)
class PrivacyUiTest {
    @get:Rule val compose = createAndroidComposeRule<OptionsActivity>()

    @Test fun opensOfflinePrivacyWithoutAGame() {
        compose.onNodeWithText("Privacy policy").performScrollTo().performClick()
        compose.onNodeWithText("RetroGBm privacy policy").assertIsDisplayed()
    }

    @Test fun opensOfflineLicencesWithoutAGame() {
        compose.onNodeWithText("Open-source licences").performScrollTo().performClick()
        compose.onNodeWithText("RetroGBm: open-source notices").assertIsDisplayed()
    }

    @Test fun clearsOnlyHistoryAndItStaysDeletedOnReopen() {
        val ctx = compose.activity
        val prefs = ctx.getSharedPreferences("retrogbm_settings_prefs", 0)
        prefs.edit().putString("privacy_test_unrelated", "keep").apply()
        try {
            val history = RecentHosts(ctx)
            history.clear()
            for (n in 1..6) history.add("192.0.2.$n")
            assertEquals(5, RecentHosts(ctx).hosts.value.size)
            history.clear()
            assertTrue(RecentHosts(ctx).hosts.value.isEmpty())
            assertEquals("keep", prefs.getString("privacy_test_unrelated", null))
        } finally {
            prefs.edit().remove("privacy_test_unrelated").apply()
        }
    }
}
