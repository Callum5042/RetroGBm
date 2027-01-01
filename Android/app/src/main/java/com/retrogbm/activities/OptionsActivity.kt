package com.retrogbm.activities

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.core.content.edit
import com.retrogbm.R
import com.retrogbm.describe
import com.retrogbm.composables.OptionsCard
import com.retrogbm.composables.OptionsDivider
import com.retrogbm.composables.OptionsInfo
import com.retrogbm.composables.OptionsSlider
import com.retrogbm.composables.OptionsSwitch
import com.retrogbm.composables.screenInsets
import com.retrogbm.composables.topBarInsets
import com.retrogbm.models.Emulator
import com.retrogbm.ui.theme.RetroGBmTheme
import com.retrogbm.utilities.FastForwardSpeeds
import com.retrogbm.utilities.getFastForwardSpeed
import com.retrogbm.utilities.setFastForwardSpeed
import kotlin.math.roundToInt

class OptionsActivity : ComponentActivity() {

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        setContent {
            RetroGBmTheme {
                Content()
            }
        }
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun Content() {
    val context = LocalContext.current as Activity

    Scaffold(
        contentWindowInsets = screenInsets,
        topBar = {
            TopAppBar(
                windowInsets = topBarInsets,
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = Color.Black,
                    titleContentColor = Color.White,
                    navigationIconContentColor = Color.White,
                    actionIconContentColor = Color.White,
                ),
                title = {
                    Text(stringResource(id = R.string.settings))
                },
                navigationIcon = {
                    IconButton(onClick = {
                        context.finish()
                    }) {
                        Icon(
                            imageVector = Icons.AutoMirrored.Filled.ArrowBack,
                            contentDescription = stringResource(id = R.string.back)
                        )
                    }
                }
            )
        },
    ) { innerPadding ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(innerPadding)
        ) {
            ListContent()
        }
    }
}

@Composable
fun ListContent() {
    val context = LocalContext.current as Activity
    val sharedPreferences = remember {
        context.getSharedPreferences("retrogbm_settings_prefs", Context.MODE_PRIVATE)
    }

    var emulationSpeed by remember {
        mutableIntStateOf(getFastForwardSpeed(context))
    }

    var enableHapticFeedback by remember {
        mutableStateOf(sharedPreferences.getBoolean("haptic_feedback", true))
    }

    var enableSound by remember {
        mutableStateOf(sharedPreferences.getBoolean("enable_sound", true))
    }

    var linearFiltering by remember {
        mutableStateOf(sharedPreferences.getBoolean("linear_filtering", false))
    }

    var skipBootRom by remember {
        mutableStateOf(sharedPreferences.getBoolean("skip_boot_rom", true))
    }
    var dmgColourisation by remember {
        mutableStateOf(sharedPreferences.getBoolean("dmg_colourisation", true))
    }
    var sgbBorder by remember {
        mutableStateOf(sharedPreferences.getBoolean("sgb_border", false))
    }

    Column(
        modifier = Modifier
            .padding(horizontal = 8.dp, vertical = 12.dp)
            .verticalScroll(rememberScrollState())
            .fillMaxWidth()
    ) {
        OptionsCard(
            title = "General"
        ) {
            OptionsSwitch(
                text = "Enable Sound",
                value = enableSound,
                onChange = { it ->
                    enableSound = it
                    sharedPreferences.edit {
                        putBoolean("enable_sound", it)
                    }

                    Emulator.emulator.setAudioEnabled(it)
                }
            )
            OptionsDivider()
            OptionsSwitch(
                text = "Enable Haptic Feedback",
                value = enableHapticFeedback,
                onChange = { it ->
                    enableHapticFeedback = it
                    sharedPreferences.edit {
                        putBoolean("haptic_feedback", it)
                    }
                }
            )
            OptionsDivider()
            OptionsSwitch(
                text = "Linear Filtering",
                value = linearFiltering,
                onChange = { it ->
                    linearFiltering = it
                    sharedPreferences.edit {
                        putBoolean("linear_filtering", it)
                    }
                }
            )
            OptionsDivider()
            OptionsSlider(
                text = "Fast-Forward Speed: ${emulationSpeed}x",
                value = emulationSpeed.toFloat(),
                // The stops between the slowest and fastest
                steps = FastForwardSpeeds.count() - 2,
                valueRange = FastForwardSpeeds.first.toFloat()..FastForwardSpeeds.last.toFloat(),
                onValueChanged = { value ->
                    emulationSpeed = value.roundToInt()
                    setFastForwardSpeed(context, emulationSpeed)
                }
            )
        }

        // The GBA core has none of these. Windows keeps them in a Game Boy menu
        OptionsCard(
            title = "Game Boy"
        ) {
            OptionsSwitch(
                text = "Skip Boot ROM",
                value = skipBootRom,
                onChange = { it ->
                    skipBootRom = it
                    sharedPreferences.edit {
                        putBoolean("skip_boot_rom", it)
                    }
                }
            )
            OptionsDivider()
            OptionsSwitch(
                text = "CGB Colours for DMG Games",
                value = dmgColourisation,
                onChange = { enabled ->
                    dmgColourisation = enabled
                    sharedPreferences.edit { putBoolean("dmg_colourisation", enabled) }
                    Emulator.emulator.setDmgColourisation(enabled)
                }
            )
            OptionsDivider()
            OptionsSwitch(
                text = "Super Game Boy Borders",
                value = sgbBorder,
                onChange = { enabled ->
                    sgbBorder = enabled
                    sharedPreferences.edit { putBoolean("sgb_border", enabled) }
                    Emulator.emulator.setSgbBorderEnabled(enabled)
                }
            )
            OptionsDivider()

            // Link play is set up on its own screen; this row shows where it stands
            val linkStatus by Emulator.emulator.linkSession.status.collectAsState()
            Column(
                modifier = Modifier
                    .fillMaxWidth()
                    .clickable { context.startActivity(Intent(context, LinkPlayActivity::class.java)) }
                    .padding(bottom = 12.dp)
            ) {
                OptionsInfo(
                    title = "Link Play",
                    text = linkStatus.describe()
                )
            }
        }

        OptionsCard(title = stringResource(R.string.about_retrogbm)) {
            LegalDocument(stringResource(R.string.privacy_policy), "privacy.txt")
            OptionsDivider()
            LegalDocument(stringResource(R.string.open_source_notices), "notices.txt")
        }
    }
}

@Composable
private fun LegalDocument(title: String, filename: String) {
    var open by rememberSaveable { mutableStateOf(false) }
    TextButton(onClick = { open = true }) { Text(title) }
    if (!open) return

    val assets = LocalContext.current.assets
    val paragraphs = remember(filename) {
        assets.open("legal/$filename").bufferedReader().use { it.readText().trim().split("\n\n") }
    }
    AlertDialog(
        onDismissRequest = { open = false },
        title = { Text(title) },
        text = { LazyColumn { items(paragraphs) { Text(it, Modifier.padding(bottom = 8.dp)) } } },
        confirmButton = {
            TextButton(onClick = { open = false }) { Text(stringResource(android.R.string.ok)) }
        },
    )
}
