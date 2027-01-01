package com.retrogbm.activities

import android.app.Activity
import com.retrogbm.composables.BackButtonHandler
import com.retrogbm.composables.EmulatorMenuBar
import com.retrogbm.composables.EmulatorScreen
import com.retrogbm.composables.screenInsets
import android.content.ContentValues
import android.content.Context
import android.content.Intent
import android.graphics.Bitmap
import android.net.Uri
import android.os.Bundle
import android.os.Environment
import android.provider.MediaStore
import android.util.Log
import android.view.InputDevice
import android.view.KeyEvent
import android.view.MotionEvent
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.activity.viewModels
import androidx.appcompat.app.AlertDialog
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SnackbarDuration
import androidx.compose.material3.SnackbarHost
import androidx.compose.material3.SnackbarHostState
import androidx.compose.material3.SnackbarResult
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import com.retrogbm.LinkState
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.core.net.toUri
import androidx.lifecycle.Lifecycle
import androidx.lifecycle.LifecycleEventObserver
import androidx.lifecycle.LifecycleObserver
import androidx.lifecycle.ProcessLifecycleOwner
import com.retrogbm.EmulatorWrapper
import com.retrogbm.LoggerWrapper
import com.retrogbm.models.EmulatorViewModel
import com.retrogbm.models.GameSession
import com.retrogbm.profile.ProfileGameData
import com.retrogbm.profile.ProfileRepository
import com.retrogbm.ui.theme.RetroGBmTheme
import com.retrogbm.utilities.SaveStateType
import java.io.File
import java.io.IOException
import java.nio.IntBuffer
import java.security.MessageDigest
import java.util.UUID
import androidx.core.graphics.createBitmap
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import com.retrogbm.CheatCode
import com.retrogbm.JoyPadButton
import com.retrogbm.profile.ProfileCheatCode
import com.retrogbm.utilities.canPlayRom
import com.retrogbm.utilities.getFastForwardSpeed
import com.retrogbm.utilities.getFileName
import com.retrogbm.utilities.isGbaFile
import com.retrogbm.utilities.readRom
import kotlin.math.abs

class EmulatorActivity : ComponentActivity() {

    private val viewModel: EmulatorViewModel by viewModels()

    private var lifecycleObserver: LifecycleObserver? = null

    private lateinit var fileName: String

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        // Load the ROM from the Uri
        val romUri = intent?.getStringExtra("ROM_URI")?.toUri()
        val romFileName = romUri?.let { getFileName(this, it) }
        if (romFileName == null) {
            Toast.makeText(this, "Could not find the ROM", Toast.LENGTH_LONG).show()
            finish()
            return
        }

        fileName = romFileName

        // After a rotation the game is already running
        if (viewModel.game == null) {
            try {
                loadRom(romUri, fileName)
            } catch (e: Exception) {
                // The file was checked before this screen opened, so this is rare
                Log.e("EmulatorActivity", "Could not load $fileName", e)
                Toast.makeText(this, "Could not open $fileName", Toast.LENGTH_LONG).show()
                finish()
                return
            }
        }

        // Observe the app lifecycle
        configureLifecycle()

        // Find that last Quick Save number
        val quickSaveMap = mutableMapOf<Int, Long>()
        val absolutePath = getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS)?.absolutePath

        for (i in 1..3) {
            val saveStatePath = absolutePath.let { "$it/SaveStates/$fileName/Quick Save $i.state" }
            val file = File(saveStatePath)
            if (file.exists()) {
                quickSaveMap[i] = readSaveStateHeader(file).dateModified
            }
        }

        val sortedByValue = quickSaveMap.toList().sortedBy { it.second }.toMap(LinkedHashMap())
        var slotNumber = if (sortedByValue.isNotEmpty()) sortedByValue.keys.last() else 1

        // Composable view
        setContent {

            // Hide the system bars while playing. Swiping from the edge shows them for a moment
            LaunchedEffect(Unit) {
                WindowInsetsControllerCompat(window, window.decorView).apply {
                    systemBarsBehavior = WindowInsetsControllerCompat.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE
                    hide(WindowInsetsCompat.Type.systemBars())
                }
            }

            // Tell the player straight away if the other player leaves mid-game
            val snackbarHostState = remember { SnackbarHostState() }
            val linkStatus by viewModel.emulator.linkSession.status.collectAsState()
            var previousLinkState by remember { mutableStateOf(linkStatus.state) }
            LaunchedEffect(linkStatus.state) {
                val wasLinked = previousLinkState == LinkState.Linked
                previousLinkState = linkStatus.state

                if (wasLinked && linkStatus.state == LinkState.Lost) {
                    val result = snackbarHostState.showSnackbar(
                        message = "Link lost. ${linkStatus.message}",
                        actionLabel = "Link Play",
                        duration = SnackbarDuration.Long
                    )

                    if (result == SnackbarResult.ActionPerformed) {
                        viewModel.emulator.pause()
                        startActivity(Intent(this@EmulatorActivity, LinkPlayActivity::class.java))
                    }
                }
            }

            RetroGBmTheme {
                Scaffold(
                    contentWindowInsets = screenInsets,
                    // Black around the game in both themes, as on Windows
                    containerColor = Color.Black,
                    snackbarHost = { SnackbarHost(snackbarHostState) },
                    topBar = {
                        val context = LocalContext.current

                        // Paths
                        // TODO: This should probably live in viewModel?
                        var slotName = "Quick Save $slotNumber"
                        val absolutePath = context.getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS)?.absolutePath

                        // Launcher for the ACTION_OPEN_DOCUMENT intent
                        val openDocumentLauncher = rememberLauncherForActivityResult(
                            contract = ActivityResultContracts.OpenDocument(),
                            onResult = { uri ->
                                if (uri != null && canPlayRom(context, uri)) {
                                    val currentActivity = context as? Activity
                                    currentActivity?.let { activity ->

                                        // This screen closes after the new one has loaded its game, so end this game first
                                        endGame()

                                        activity.finish()
                                        val intent = Intent(activity, activity::class.java).apply {
                                            putExtra("ROM_URI", uri.toString())
                                            addFlags(Intent.FLAG_ACTIVITY_CLEAR_TOP or Intent.FLAG_ACTIVITY_NEW_TASK)
                                        }

                                        activity.startActivity(intent)
                                    }
                                }
                            }
                        )

                        // Save state intent
                        val saveStateLauncher = rememberLauncherForActivityResult(
                            contract = ActivityResultContracts.StartActivityForResult()
                        ) { result ->
                            if (result.resultCode == RESULT_OK) {
                                // Retrieve data from the result Intent
                                val slotStr = result.data?.getStringExtra("Slot") ?: "Unknown"
                                val stateType = result.data?.getSerializableExtra("StateType") as SaveStateType

                                handleSaveState(
                                    viewModel.emulator,
                                    absolutePath!!,
                                    fileName,
                                    slotStr,
                                    stateType,
                                    context
                                )
                            }
                        }

                        EmulatorMenuBar(
                            onQuickSave = {
                                slotNumber++
                                if (slotNumber > 3) {
                                    slotNumber = 1
                                }

                                slotName = "Quick Save $slotNumber"
                                handleSaveState(
                                    viewModel.emulator,
                                    absolutePath!!,
                                    fileName,
                                    slotName,
                                    SaveStateType.Save,
                                    context
                                )
                            },
                            onQuickLoad = {
                                handleSaveState(
                                    viewModel.emulator,
                                    absolutePath!!,
                                    fileName,
                                    slotName,
                                    SaveStateType.Load,
                                    context
                                )
                            },
                            onEmulationSpeed = {

                            },
                            onLoadRom = {
                                openDocumentLauncher.launch(arrayOf("*/*"))
                            },
                            onSaveState = {
                                val intent = Intent(context, SaveStateActivity::class.java)
                                intent.putExtra("RomFileName", fileName)
                                intent.putExtra("StateType", SaveStateType.Save)
                                saveStateLauncher.launch(intent)
                            },
                            onLoadState = {
                                val intent = Intent(context, SaveStateActivity::class.java)
                                intent.putExtra("RomFileName", fileName)
                                intent.putExtra("StateType", SaveStateType.Load)
                                saveStateLauncher.launch(intent)
                            },
                            onRestart = {
                                if (viewModel.emulator.isRunning()) {
                                    viewModel.emulator.restart()

                                    // There is nothing left to rewind to
                                    viewModel.setRewinding(false)
                                }
                            },
                            onStop = {
                                endGame()

                                // Leaving the game ends any link session
                                viewModel.emulator.linkSession.disconnect()

                                // Back to the ROM list this game was opened from
                                finish()
                            },
                            onOptions = {
                                viewModel.emulator.pause()

                                val intent = Intent(context, OptionsActivity::class.java)
                                context.startActivity(intent)
                            },
                            onCheats = {
                                viewModel.emulator.pause()

                                val intent = Intent(context, CheatsActivity::class.java)
                                context.startActivity(intent)
                            },
                            onLinkPlay = {
                                viewModel.emulator.pause()

                                val intent = Intent(context, LinkPlayActivity::class.java)
                                context.startActivity(intent)
                            },
                            onScreenshot = {
                                viewModel.emulator.pause()
                                try {
                                    // Native resolution: GB/GBC, SGB border, or GBA.
                                    val pixels = viewModel.emulator.getVideoBuffer()
                                    val bitmap = when (pixels.size) {
                                        240 * 160 -> createBitmap(240, 160)
                                        256 * 224 -> createBitmap(256, 224)
                                        else -> createBitmap(160, 144)
                                    }
                                    bitmap.copyPixelsFromBuffer(IntBuffer.wrap(pixels))
                                    saveScreenshotToGallery(bitmap)
                                    Toast.makeText(context, "Screenshot saved to Pictures/RetroGBm", Toast.LENGTH_SHORT).show()
                                } catch (e: Exception) {
                                    Log.e("EmulatorActivity", "Unable to save screenshot", e)
                                    Toast.makeText(context, "Could not save screenshot", Toast.LENGTH_SHORT).show()
                                } finally {
                                    viewModel.emulator.resume()
                                }
                            }
                        )
                    }
                ) { innerPadding ->
                    EmulatorScreen(innerPadding)
                    BackButtonHandler(onQuit = {
                        endGame()
                        finish()
                    })

                    val gameError by viewModel.gameError.collectAsState()
                    gameError?.let { error ->
                        val close = {
                            endGame()
                            finish()
                        }

                        androidx.compose.material3.AlertDialog(
                            onDismissRequest = close,
                            title = { Text("Game stopped") },
                            text = { Text("The game stopped because of a problem and can't carry on.\n\nDetails: $error") },
                            confirmButton = { TextButton(onClick = close) { Text("OK") } }
                        )
                    }
                }
            }
        }
    }

    override fun onDestroy() {
        super.onDestroy()

        // It belongs to this screen, so remove it even when a rotation is about to make another
        lifecycleObserver?.let { ProcessLifecycleOwner.get().lifecycle.removeObserver(it) }

        if (!isChangingConfigurations) {
            endGame()
        }
    }

    private fun saveScreenshotToGallery(bitmap: Bitmap) {
        val values = ContentValues().apply {
            put(MediaStore.Images.Media.DISPLAY_NAME, "RetroGBm-${UUID.randomUUID()}.png")
            put(MediaStore.Images.Media.MIME_TYPE, "image/png")
            put(MediaStore.Images.Media.RELATIVE_PATH, "${Environment.DIRECTORY_PICTURES}/RetroGBm")
            put(MediaStore.Images.Media.IS_PENDING, 1)
        }
        val collection = MediaStore.Images.Media.getContentUri(MediaStore.VOLUME_EXTERNAL_PRIMARY)
        val uri = contentResolver.insert(collection, values)
            ?: throw IOException("Could not create screenshot")

        try {
            contentResolver.openOutputStream(uri)?.use { out ->
                if (!bitmap.compress(Bitmap.CompressFormat.PNG, 100, out)) {
                    throw IOException("Could not encode screenshot")
                }
            } ?: throw IOException("Could not open screenshot")

            val published = ContentValues().apply {
                put(MediaStore.Images.Media.IS_PENDING, 0)
            }
            if (contentResolver.update(uri, published, null, null) != 1) {
                throw IOException("Could not publish screenshot")
            }
        } catch (e: Exception) {
            try {
                contentResolver.delete(uri, null, null)
            } catch (cleanup: Exception) {
                e.addSuppressed(cleanup)
            }
            throw e
        }
    }

    // Saves and stops the game. Does nothing if it has already ended
    private fun endGame() {
        viewModel.endGame { game ->
            autoSave(game)
            updateProfile(game)
        }
    }

    override fun onResume() {
        super.onResume()
        if (viewModel.game != null) {
            viewModel.emulator.resume()

            // The speed may have been changed in the settings
            viewModel.setFastForward(viewModel.fastForward.value, getFastForwardSpeed(this))
        }
    }

    override fun onPause() {
        super.onPause()
        if (viewModel.game != null) {
            viewModel.emulator.pause()
        }
    }

    override fun onGenericMotionEvent(event: MotionEvent): Boolean {
        val isGamepad = event.source and InputDevice.SOURCE_JOYSTICK == InputDevice.SOURCE_JOYSTICK ||
                event.source and InputDevice.SOURCE_GAMEPAD == InputDevice.SOURCE_GAMEPAD ||
                event.source and InputDevice.SOURCE_DPAD == InputDevice.SOURCE_DPAD

        if (event.action == MotionEvent.ACTION_MOVE && isGamepad) {

            // LEFT JOYSTICK
            val lx = getCenteredAxis(event, MotionEvent.AXIS_X)
            val ly = getCenteredAxis(event, MotionEvent.AXIS_Y)

            // DPAD HAT
            val hatX = event.getAxisValue(MotionEvent.AXIS_HAT_X)
            val hatY = event.getAxisValue(MotionEvent.AXIS_HAT_Y)

            // Combined joystick + dpad
            val finalX = if (hatX != 0f) hatX else lx
            val finalY = if (hatY != 0f) hatY else ly

            // Digital mapping
            viewModel.emulator.pressButton(JoyPadButton.Left,  finalX < -0.3f)
            viewModel.emulator.pressButton(JoyPadButton.Right, finalX >  0.3f)
            viewModel.emulator.pressButton(JoyPadButton.Up,    finalY < -0.3f)
            viewModel.emulator.pressButton(JoyPadButton.Down,  finalY >  0.3f)

            return true
        }

        return super.onGenericMotionEvent(event)
    }

    private fun getCenteredAxis(event: MotionEvent, axis: Int): Float {
        val range = event.device?.getMotionRange(axis, event.source)
        return if (range != null) {
            val value = event.getAxisValue(axis)
            if (abs(value) > range.flat) value else 0f
        } else 0f
    }

    override fun onKeyDown(keyCode: Int, event: KeyEvent): Boolean {
        when (keyCode) {
            KeyEvent.KEYCODE_BUTTON_A -> viewModel.emulator.pressButton(JoyPadButton.A, true)
            KeyEvent.KEYCODE_BUTTON_B -> viewModel.emulator.pressButton(JoyPadButton.B, true)
            KeyEvent.KEYCODE_BUTTON_Y -> viewModel.emulator.pressButton(JoyPadButton.A, true)
            KeyEvent.KEYCODE_BUTTON_X -> viewModel.emulator.pressButton(JoyPadButton.B, true)
            KeyEvent.KEYCODE_BUTTON_START -> viewModel.emulator.pressButton(JoyPadButton.Start, true)
            KeyEvent.KEYCODE_BUTTON_SELECT -> viewModel.emulator.pressButton(JoyPadButton.Select, true)
            KeyEvent.KEYCODE_BUTTON_L1 -> viewModel.emulator.pressButton(JoyPadButton.L, true)
            KeyEvent.KEYCODE_BUTTON_R1 -> viewModel.emulator.pressButton(JoyPadButton.R, true)
            KeyEvent.KEYCODE_BUTTON_L2 -> viewModel.setRewinding(true)

            else -> return super.onKeyDown(keyCode, event)
        }
        return true
    }

    override fun onKeyUp(keyCode: Int, event: KeyEvent): Boolean {
        when (keyCode) {
            KeyEvent.KEYCODE_BUTTON_A -> viewModel.emulator.pressButton(JoyPadButton.A, false)
            KeyEvent.KEYCODE_BUTTON_B -> viewModel.emulator.pressButton(JoyPadButton.B, false)
            KeyEvent.KEYCODE_BUTTON_Y -> viewModel.emulator.pressButton(JoyPadButton.A, false)
            KeyEvent.KEYCODE_BUTTON_X -> viewModel.emulator.pressButton(JoyPadButton.B, false)
            KeyEvent.KEYCODE_BUTTON_START -> viewModel.emulator.pressButton(JoyPadButton.Start, false)
            KeyEvent.KEYCODE_BUTTON_SELECT -> viewModel.emulator.pressButton(JoyPadButton.Select, false)
            KeyEvent.KEYCODE_BUTTON_L1 -> viewModel.emulator.pressButton(JoyPadButton.L, false)
            KeyEvent.KEYCODE_BUTTON_R1 -> viewModel.emulator.pressButton(JoyPadButton.R, false)
            KeyEvent.KEYCODE_BUTTON_L2 -> viewModel.setRewinding(false)

            else -> return super.onKeyUp(keyCode, event)
        }
        return true
    }

    private fun configureLifecycle() {
        val observer = LifecycleEventObserver { _, event ->
            val game = viewModel.game ?: return@LifecycleEventObserver

            when (event) {
                Lifecycle.Event.ON_PAUSE -> viewModel.emulator.pause()
                Lifecycle.Event.ON_RESUME -> {
                    viewModel.emulator.resume()
                    game.startClock()
                }
                Lifecycle.Event.ON_STOP -> {
                    game.stopClock()

                    // Android can close the app from here without warning
                    autoSave(game)
                    updateProfile(game)
                }
                else -> {}
            }
        }

        lifecycleObserver = observer
        ProcessLifecycleOwner.get().lifecycle.addObserver(observer)
    }

    private fun loadRom(uri: Uri?, fileName: String) {
        val bytes = readRom(this, uri!!) ?: throw IOException("The file is too big")
        val absolutePath = getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS)?.absolutePath

        LoggerWrapper().info("Loading ROM file: $absolutePath/$fileName")

        // Get the shared options
        val sharedPreferences = this.baseContext.getSharedPreferences(
            "retrogbm_settings_prefs",
            MODE_PRIVATE
        )

        // Set battery path and possible create the folder
        val batteryPath = absolutePath?.let { "$it/RomData" } ?: return
        val batteryPathFolder = File(batteryPath)
        if (!batteryPathFolder.exists()) {
            batteryPathFolder.mkdirs()
            Log.i("LoadROM", "Created folder $batteryPath")
        }

        // Get boot rom options
        val skipBootRom = sharedPreferences.getBoolean("skip_boot_rom", true)

        // Load ROM. GBA saves use the raw .sav layout other emulators share, so their saves can be copied in.
        if (isGbaFile(fileName)) {
            if (!viewModel.emulator.loadGbaRom(bytes, "$batteryPath/$fileName.sav")) {
                throw IOException("The file isn't a GBA ROM")
            }
        } else {
            val batteryFilePath = batteryPath.let { "$it/$fileName.save" }
            viewModel.emulator.loadRom(bytes, batteryFilePath, skipBootRom,
                sharedPreferences.getBoolean("dmg_colourisation", true),
                sharedPreferences.getBoolean("sgb_border", false))
        }

        val checksum = calculateFileChecksum(bytes)

        // Audio
        val enableSound = sharedPreferences.getBoolean("enable_sound", true)
        viewModel.emulator.setAudioEnabled(enableSound)

        // Load the cheats
        val profilePath = absolutePath.let { "$it/profile.json" }

        val profileRepository = ProfileRepository()
        val profileData = profileRepository.loadProfileData(profilePath)

        val profileGameData = profileData.gameData.find { p -> p.checksum == checksum }

        profileGameData?.cheats?.let { cheats ->
            val cheats = cheats.map { it ->
                CheatCode(
                    name = it.name,
                    code = it.code.split("\r\n").toTypedArray(),
                    enabled = false
                )
            }

            viewModel.emulator.setCheatCodes(cheats.toTypedArray())
        }

        // Emulator background thread
        viewModel.startGame(GameSession(fileName, checksum))
    }

    private fun autoSave(game: GameSession) {
        // Keep the last good AutoSave rather than one of a game that can't carry on
        if (viewModel.gameError.value != null) {
            return
        }

        val folder = File(getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS), "SaveStates/${game.fileName}")
        try {
            folder.mkdirs()
            viewModel.emulator.saveState(File(folder, "AutoSave.state").absolutePath)
        } catch (e: Exception) {
            Log.e("EmulatorActivity", "Unable to autosave", e)
        }
    }

    private fun updateProfile(game: GameSession) {
        try {
            saveToProfile(game)
        } catch (e: Exception) {
            Log.e("EmulatorActivity", "Unable to update profile", e)
            Toast.makeText(this, "Unable to update the profile", Toast.LENGTH_LONG).show()
        }
    }

    private fun saveToProfile(game: GameSession) {

        val absolutePath = getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS)?.absolutePath
        val profilePath = absolutePath?.let { "$it/profile.json" } ?: "profile.json"

        // Update the total time
        val profileRepository = ProfileRepository()
        val profileData = profileRepository.loadProfileData(profilePath)

        var profileGameData = profileData.gameData.find { p -> p.fileName == game.fileName }
        if (profileGameData == null) {
            profileGameData = ProfileGameData(
                name = game.fileName,
                checksum = game.checksum,
                lastPlayed = null,
                totalPlayTimeMinutes = 0,
                fileName = game.fileName,
                cheats = mutableListOf()
            )

            profileData.gameData.add(profileGameData)
        }

        profileGameData.lastPlayed = game.started
        profileGameData.totalPlayTimeMinutes += game.takeMinutes()

        // Save cheats
        profileGameData.cheats = viewModel.emulator.getCheatCodes().map { it ->
            ProfileCheatCode(
                name = it.name,
                code = it.code.joinToString(separator = "\r\n")
            )
        }.toMutableList()

        // Attempt to save the last played to the profile
        profileRepository.saveProfileData(profilePath, profileData)
    }

    private fun calculateFileChecksum(bytes: ByteArray, algorithm: String = "SHA-256"): String {
        // Initialize MessageDigest with the chosen algorithm (SHA-256 by default)
        val messageDigest = MessageDigest.getInstance(algorithm)
        messageDigest.update(bytes)

        // Calculate the checksum and format as hexadecimal
        return messageDigest.digest().joinToString("") { "%02x".format(it) }
    }

    private fun handleSaveState(emulator: EmulatorWrapper,
                                absolutePath: String,
                                fileName: String,
                                slotName: String,
                                stateType: SaveStateType,
                                context: Context) {
        // Create path
        val saveStatePath = absolutePath.let { "$it/SaveStates/$fileName/$slotName.state" }

        // Make the missing directories
        val saveStateFolder = absolutePath.let { "$it/SaveStates/$fileName/" }
        val folder = File(saveStateFolder)
        if (!folder.exists()) {
            folder.mkdirs()
            Log.i("SaveState", "Created folder $saveStateFolder")
        }

        // Only Quick Load gets here, as the Load State screen lists the ones there are
        if (stateType == SaveStateType.Load && !File(saveStatePath).exists()) {
            Toast.makeText(context, "No quick save for this game yet", Toast.LENGTH_SHORT).show()
            return
        }

        // Save or load
        try {
            if (stateType == SaveStateType.Save) {
                emulator.saveState(saveStatePath)
                Log.i("SaveState", "State saved to $saveStatePath")
            } else if (stateType == SaveStateType.Load) {
                emulator.loadState(saveStatePath)

                // There is nothing left to rewind to
                viewModel.setRewinding(false)
                Log.i("SaveState", "State loaded from $saveStatePath")
            }

            Toast.makeText(context, if (stateType == SaveStateType.Save) "State Saved" else "State Loaded", Toast.LENGTH_SHORT).show()
        }
        catch (ex: Exception) {
            val builder = AlertDialog.Builder(context)
            builder
                .setMessage(ex.message)
                .setTitle(if (stateType == SaveStateType.Save) "Couldn't save" else "Couldn't load")
                .setPositiveButton("OK", null)

            val dialog = builder.create()
            dialog.show()
        }
    }
}

