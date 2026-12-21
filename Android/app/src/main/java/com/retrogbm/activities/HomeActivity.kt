package com.retrogbm.activities

import android.app.Activity
import android.content.Context
import android.content.Intent
import android.net.Uri
import android.os.Bundle
import android.os.Environment
import android.util.Log
import android.view.View
import android.view.WindowInsets
import android.view.WindowInsetsController
import androidx.activity.ComponentActivity
import androidx.activity.compose.BackHandler
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.compose.setContent
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.PaddingValues
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.Close
import androidx.compose.material.icons.filled.FileOpen
import androidx.compose.material.icons.filled.FolderOpen
import androidx.compose.material.icons.filled.MoreVert
import androidx.compose.material.icons.filled.Search
import androidx.compose.material.icons.filled.Settings
import androidx.compose.material.icons.filled.Check
import androidx.compose.material.icons.filled.Star
import androidx.compose.material.icons.outlined.StarOutline
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TextField
import androidx.compose.material3.TextFieldDefaults
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateListOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.FocusRequester
import androidx.compose.ui.focus.focusRequester
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.ui.hapticfeedback.HapticFeedbackType
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.platform.LocalHapticFeedback
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.tooling.preview.Preview
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.core.net.toUri
import androidx.core.view.WindowCompat
import androidx.core.view.WindowInsetsCompat
import androidx.core.view.WindowInsetsControllerCompat
import androidx.documentfile.provider.DocumentFile
import com.retrogbm.FeatureFlags
import com.retrogbm.R
import com.retrogbm.profile.ProfileGameData
import com.retrogbm.profile.ProfileRepository
import com.retrogbm.ui.theme.RetroGBmTheme
import com.retrogbm.utilities.TimeFormatter
import com.retrogbm.utilities.canPlayRom
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.launch
import java.io.File
import java.security.MessageDigest
import java.text.SimpleDateFormat
import java.util.Date
import java.util.Locale
import kotlin.time.Duration.Companion.minutes

data class FileInfo(val fileName: String, var fileUri: Uri?)

// Favourites first, then by name
val RomListOrder: Comparator<ProfileRomGameData> =
    compareByDescending<ProfileRomGameData> { it.favourite }.thenBy(String.CASE_INSENSITIVE_ORDER) { it.title }

private val FavouriteColour = Color(0xFFFFC107)

// Saves are one at a time, so quick taps can't load and save the profile over each other
private val FavouriteLock = Any()

// Sets a game's favourite in the profile, which is matched by file name like the play stats
private fun saveFavourite(context: Context, title: String, fileUri: Uri?, favourite: Boolean) = synchronized(FavouriteLock) {
    val absolutePath = context.getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS)?.absolutePath
    val profilePath = absolutePath?.let { "$it/profile.json" } ?: "profile.json"

    val profileRepository = ProfileRepository()
    val profileData = profileRepository.loadProfileData(profilePath)

    var entry = profileData.gameData.find { it.fileName == title }
    if (entry == null) {
        // A game that has never been played has no entry yet. Give it the checksum, as Windows looks the entry up by checksum
        entry = ProfileGameData(
            name = title,
            fileName = title,
            checksum = fileUri?.let { romChecksum(context, it) } ?: "",
            lastPlayed = null,
            totalPlayTimeMinutes = 0,
            cheats = mutableListOf()
        )
        profileData.gameData.add(entry)
    }

    entry.favourite = favourite
    profileRepository.saveProfileData(profilePath, profileData)
}

// SHA-256 of the ROM, the same as EmulatorActivity and Windows use
private fun romChecksum(context: Context, uri: Uri): String {
    return try {
        val digest = MessageDigest.getInstance("SHA-256")
        context.contentResolver.openInputStream(uri)?.use { stream ->
            val buffer = ByteArray(8192)
            while (true) {
                val length = stream.read(buffer)
                if (length == -1) break
                digest.update(buffer, 0, length)
            }
        }
        digest.digest().joinToString("") { "%02x".format(it) }
    } catch (e: Exception) {
        Log.w("HomeActivity", "Could not hash $uri", e)
        ""
    }
}

class HomeActivity : ComponentActivity() {

    companion object {
        private const val ROM_DIRECTORY_KEY = "rom_directory"
        private val RomExtensions = if (FeatureFlags.GameBoyAdvance) listOf(".gb", ".gbc", ".gba") else listOf(".gb", ".gbc")
    }

    // Dependency
    private val profileRepository = ProfileRepository()

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        // Path variables
        val absolutePath = getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS)?.absolutePath
        val profilePath = absolutePath?.let { "$it/profile.json" } ?: "profile.json"
        // val romPath = absolutePath?.let { "$it/ROMS" }

        val profileData = profileRepository.loadProfileData(profilePath)

        // The ROM folder is device specific, so it is kept in the settings rather than the shared profile
        val sharedPreferences = getSharedPreferences("retrogbm_settings_prefs", MODE_PRIVATE)
        if (!sharedPreferences.contains(ROM_DIRECTORY_KEY)) {
            // Older versions kept it in the profile. Only a content:// URI is usable here, a
            // profile copied from Windows holds a Windows path
            val legacyRomPath = profileRepository.loadLegacyRomDirectory(profilePath)
            val romDirectory = if (legacyRomPath?.startsWith("content://") == true) legacyRomPath else ""
            sharedPreferences.edit().putString(ROM_DIRECTORY_KEY, romDirectory).apply()
        }

        val romPathIntent = intent.getStringExtra("ROM_DIRECTORY")
        if (!romPathIntent.isNullOrEmpty()) {
            sharedPreferences.edit().putString(ROM_DIRECTORY_KEY, romPathIntent).apply()
        }

        var romPath = sharedPreferences.getString(ROM_DIRECTORY_KEY, "")

        if (romPath.isNullOrEmpty()) {
            romPath = absolutePath?.let { "$it/ROMS" }

            val files = listFilesInDirectory(romPath!!)
            files.forEach{ file ->
                Log.i("ROMFiles", "File: $file")
            }

            val previewData = convertFilesToGameData(files)
            val previewMap = previewData.associateBy { it.title }

            profileData.gameData.forEach { gameData ->
                previewMap[gameData.fileName]?.let { previewGameData ->
                    previewGameData.favourite = gameData.favourite
                    if (gameData.lastPlayed != null) {
                        previewGameData.lastPlayed = formatDateModified(gameData.lastPlayed!!)
                        previewGameData.totalPlayTimeMinutes = formatTimePlayed(gameData.totalPlayTimeMinutes.toDouble())
                    }
                }
            }

            previewData.sortWith(RomListOrder)
            val previewRomData = ProfileRomData(previewData)

            setContent {
                RetroGBmTheme {
                    Content(previewRomData)
                }
            }

        } else {

            val files = listRomFilesFromUri(this, Uri.parse(romPath))
            val previewData = convertFilesToGameData(files)
            val previewMap = previewData.associateBy { it.title }

            profileData.gameData.forEach { gameData ->
                previewMap[gameData.fileName]?.let { previewGameData ->
                    previewGameData.favourite = gameData.favourite
                    if (gameData.lastPlayed != null) {
                        previewGameData.lastPlayed = formatDateModified(gameData.lastPlayed!!)
                        previewGameData.totalPlayTimeMinutes = formatTimePlayed(gameData.totalPlayTimeMinutes.toDouble())
                    }
                }
            }

            previewData.sortWith(RomListOrder)
            val previewRomData = ProfileRomData(previewData)

            setContent {
                RetroGBmTheme {
                    Content(previewRomData)
                }
            }
        }
    }

    private fun convertFilesToGameData(files: List<FileInfo>) : MutableList<ProfileRomGameData> {
        return files.map { fileName ->
            ProfileRomGameData(
                title = fileName.fileName,
                lastPlayed = "Never Played",
                totalPlayTimeMinutes = "No Time Played",
                fileUri = fileName.fileUri
            )
        }.sortedBy {
            gameData -> gameData.title
        }.toMutableList()
    }

    private fun isRomFile(name: String?): Boolean {
        return name != null && RomExtensions.any { name.endsWith(it, ignoreCase = true) }
    }

    private fun listFilesInDirectory(directoryPath: String) : List<FileInfo> {
        val filteredFiles = mutableListOf<FileInfo>()

        val directory = File(directoryPath)
        if (directory.exists() && directory.isDirectory) {
            val files = directory.listFiles()
            if (files != null) {
                for (file in files) {
                    if (file.isFile && isRomFile(file.name)) {
                        filteredFiles.add(FileInfo(file.name, file.toUri()))
                    }
                }
            } else {
                Log.d("ROMFiles", "The directory is empty or an error occurred.")
            }
        } else {
            Log.d("ROMFiles", "The specified path is not a valid directory.")
        }

        return filteredFiles
    }

    private fun listRomFilesFromUri(context: Context, treeUri: Uri): List<FileInfo> {
        val filteredFiles = mutableListOf<FileInfo>()
        val pickedDir = DocumentFile.fromTreeUri(context, treeUri)

        if (pickedDir != null && pickedDir.isDirectory) {
            val children = pickedDir.listFiles()
            for (file in children) {
                if (file.isFile && isRomFile(file.name)) {
                    filteredFiles.add(FileInfo(file.name!!, file.uri))
                }
            }
        } else {
            Log.d("ROMFiles", "The specified URI is not a valid directory or is null.")
        }

        return filteredFiles
    }

    private fun formatDateModified(dateModified: Date): String {
        // Format the date as "yyyy/MM/dd"
        val formatter = SimpleDateFormat("dd/MM/yyyy", Locale.ENGLISH)
        return formatter.format(dateModified)
    }

    private fun formatTimePlayed(timePlayed: Double): String {
        val timeFormatter = TimeFormatter()
        return timeFormatter.formatTimePlayed(timePlayed.minutes)
    }
}

data class ProfileRomGameData(
    var title: String,
    var lastPlayed: String,
    var totalPlayTimeMinutes: String,
    var fileUri: Uri?,
    var favourite: Boolean = false
)

data class ProfileRomData(
    val gameData: MutableList<ProfileRomGameData>
)

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun Content(previewRomData: ProfileRomData) {

    val context = LocalContext.current

    var showMenu by remember { mutableStateOf(false) }

    // Search state. The field replaces the title while search is open
    var searchActive by rememberSaveable { mutableStateOf(false) }
    var searchQuery by rememberSaveable { mutableStateOf("") }
    val searchFocusRequester = remember { FocusRequester() }

    fun closeSearch() {
        searchActive = false
        searchQuery = ""
    }

    BackHandler(enabled = searchActive) { closeSearch() }

    LaunchedEffect(searchActive) {
        if (searchActive) searchFocusRequester.requestFocus()
    }

    // Launcher for the ACTION_OPEN_DOCUMENT intent
    val openDocumentLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument(),
        onResult = { uri ->
            if (uri != null && canPlayRom(context, uri)) {
                val intent = Intent(context, EmulatorActivity::class.java)
                intent.putExtra("ROM_URI", uri.toString())
                context.startActivity(intent)
            }
        }
    )

    // Launcher for the ACTION_OPEN_DOCUMENT intent
    val openRomDirectoryDocumentLauncher = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocumentTree(),
        onResult = { uri ->
            if (uri != null) {

                context.contentResolver.takePersistableUriPermission(
                    uri,
                    Intent.FLAG_GRANT_READ_URI_PERMISSION or Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                )

                val activity = context as? Activity
                val newIntent = Intent(context, HomeActivity::class.java).apply {
                    putExtra("ROM_DIRECTORY", uri.toString())
                }

                context.startActivity(newIntent)
                activity?.finish()
            }
        }
    )

    Scaffold(
        topBar = {
            TopAppBar(
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = Color.Black,
                    titleContentColor = Color.White,
                    navigationIconContentColor = Color.White,
                    actionIconContentColor = Color.White,
                ),
                navigationIcon = {
                    if (searchActive) {
                        IconButton(onClick = { closeSearch() }) {
                            Icon(
                                imageVector = Icons.AutoMirrored.Filled.ArrowBack,
                                contentDescription = "Close search"
                            )
                        }
                    }
                },
                title = {
                    if (searchActive) {
                        TextField(
                            value = searchQuery,
                            onValueChange = { searchQuery = it },
                            placeholder = { Text("Search games") },
                            singleLine = true,
                            keyboardOptions = KeyboardOptions(imeAction = ImeAction.Search),
                            colors = TextFieldDefaults.colors(
                                focusedContainerColor = Color.Transparent,
                                unfocusedContainerColor = Color.Transparent,
                                focusedIndicatorColor = Color.Transparent,
                                unfocusedIndicatorColor = Color.Transparent,
                                focusedTextColor = Color.White,
                                unfocusedTextColor = Color.White,
                                cursorColor = Color.White,
                                focusedPlaceholderColor = Color.Gray,
                                unfocusedPlaceholderColor = Color.Gray,
                            ),
                            modifier = Modifier
                                .fillMaxWidth()
                                .focusRequester(searchFocusRequester)
                        )
                    } else {
                        Text("RetroGBm")
                    }
                },
                actions = {
                    if (searchActive) {
                        if (searchQuery.isNotEmpty()) {
                            IconButton(onClick = { searchQuery = "" }) {
                                Icon(
                                    imageVector = Icons.Filled.Close,
                                    contentDescription = "Clear search"
                                )
                            }
                        }
                    } else {
                        IconButton(onClick = { searchActive = true }) {
                            Icon(
                                imageVector = Icons.Filled.Search,
                                contentDescription = "Search"
                            )
                        }
                        IconButton(onClick = {
                            openDocumentLauncher.launch(arrayOf("*/*"))
                        }) {
                            Icon(
                                imageVector = Icons.Filled.FileOpen,
                                contentDescription = "Load ROM"
                            )
                        }
                        // Menu
                        Box {
                            // Overflow Menu
                            IconButton(onClick = { showMenu = !showMenu }) {
                                Icon(
                                    imageVector = Icons.Filled.MoreVert,
                                    contentDescription = "More Options"
                                )
                            }

                            // Dropdown menu
                            DropdownMenu(
                                expanded = showMenu,
                                onDismissRequest = { showMenu = false },
                            ) {
                                DropdownMenuItem(
                                    text = { Text(stringResource(id = R.string.open_rom_directory)) },
                                    leadingIcon = { Icon(Icons.Filled.FolderOpen, null) },
                                    onClick = {
                                        showMenu = false

                                        openRomDirectoryDocumentLauncher.launch(null)
                                    }
                                )
                                HorizontalDivider()
                                DropdownMenuItem(
                                    text = { Text(stringResource(id = R.string.settings)) },
                                    leadingIcon = { Icon(Icons.Filled.Settings, null) },
                                    onClick = {
                                        showMenu = false

                                        val intent = Intent(context, OptionsActivity::class.java)
                                        context.startActivity(intent)
                                    }
                                )
                            }
                        }
                    }
                },
            )
        },
    ) { innerPadding ->
        BodyContent(previewRomData, innerPadding, searchQuery)
    }
}

@Composable
fun BodyContent(previewRomData: ProfileRomData, innerPadding: PaddingValues, searchQuery: String = "") {
    val context = LocalContext.current
    val scope = rememberCoroutineScope()

    // Kept as state so toggling a favourite re-sorts the list straight away, and searching keeps the toggle
    val games = remember(previewRomData) { mutableStateListOf<ProfileRomGameData>().apply { addAll(previewRomData.gameData) } }

    val query = searchQuery.trim()
    val visibleGames =
        if (query.isEmpty()) games
        else games.filter { it.title.contains(query, ignoreCase = true) }

    fun toggleFavourite(game: ProfileRomGameData) {
        val index = games.indexOf(game)
        if (index == -1) return

        val favourite = !game.favourite
        games[index] = game.copy(favourite = favourite)
        games.sortWith(RomListOrder)

        // Hashing a never played ROM reads the whole file, so keep it off the main thread
        scope.launch(Dispatchers.IO) {
            try {
                saveFavourite(context, game.title, game.fileUri, favourite)
            } catch (e: Exception) {
                Log.e("HomeActivity", "Could not save favourite for ${game.title}", e)
            }
        }
    }

    Column(
        modifier = Modifier
            .fillMaxSize() // Ensure system bars are handled properly
            .padding(innerPadding)  // Adjust padding if needed
    ) {
        if (games.isEmpty()) {
            NoRomFound()
        } else if (visibleGames.isEmpty()) {
            NoRomFound("No games match \"$query\"")
        } else {
            List(games = visibleGames, onToggleFavourite = ::toggleFavourite)
        }
    }
}

@Composable
fun List(games: List<ProfileRomGameData>, onToggleFavourite: (ProfileRomGameData) -> Unit) {
    LazyColumn(
        modifier = Modifier
            .fillMaxSize(),
    ) {
        items(games, key = { it.title }) { gameData ->
            RomInfoCard(
                title = gameData.title,
                time = gameData.totalPlayTimeMinutes,
                date = gameData.lastPlayed,
                fileUri = gameData.fileUri,
                favourite = gameData.favourite,
                onToggleFavourite = { onToggleFavourite(gameData) }
            )
            HorizontalDivider(
                color = Color.Gray, // Color of the border
                thickness = 1.dp,   // Thickness of the border
                modifier = Modifier.padding(vertical = 0.dp)
            )
        }
    }
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun RomInfoCard(
    title: String,
    time: String,
    date: String,
    fileUri: Uri?,
    favourite: Boolean = false,
    onToggleFavourite: () -> Unit = {}
) {

    val context = LocalContext.current
    val haptics = LocalHapticFeedback.current
    val titleColor = MaterialTheme.colorScheme.onSurface
    val subtitleColor = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.7f)

    // Long press opens the game's menu, Android's version of right-click
    var showMenu by remember { mutableStateOf(false) }

    Box {
        Column(
            modifier = Modifier
                .padding(horizontal = 0.dp)
                .combinedClickable(
                    onClick = {
                        val intent = Intent(context, EmulatorActivity::class.java)

                        if (fileUri != null) {
                            intent.putExtra("ROM_URI", fileUri.toString())
                        } else {
                            intent.putExtra("ROM_TITLE", title)
                        }

                        context.startActivity(intent)
                    },
                    onLongClick = {
                        haptics.performHapticFeedback(HapticFeedbackType.LongPress)
                        showMenu = true
                    }
                )
        ) {
            Row(
                modifier = Modifier
                    .padding(horizontal = 8.dp)
                    .fillMaxWidth(),
                verticalAlignment = Alignment.CenterVertically
            ) {
                if (favourite) {
                    Icon(
                        imageVector = Icons.Filled.Star,
                        contentDescription = stringResource(id = R.string.favourite),
                        tint = FavouriteColour,
                        modifier = Modifier.size(16.dp)
                    )
                    Spacer(modifier = Modifier.width(4.dp))
                }
                Text(
                    text = title,
                    modifier = Modifier
                        .weight(1f)
                        .horizontalScroll(rememberScrollState()),
                    color = titleColor
                )
            }
            Row(
                modifier = Modifier
                    .padding(horizontal = 8.dp)
                    .fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Text(
                    text = time,
                    modifier = Modifier,
                    color = subtitleColor,
                    fontSize = 12.sp
                )
                Text(
                    text = date,
                    modifier = Modifier,
                    color = subtitleColor,
                    fontSize = 12.sp
                )
            }
        }

        DropdownMenu(
            expanded = showMenu,
            onDismissRequest = { showMenu = false },
        ) {
            DropdownMenuItem(
                text = { Text(stringResource(id = R.string.favourite)) },
                leadingIcon = {
                    if (favourite) {
                        Icon(Icons.Filled.Star, null, tint = FavouriteColour)
                    } else {
                        Icon(Icons.Outlined.StarOutline, null)
                    }
                },
                // Ticked like the Windows menu while the game is a favourite
                trailingIcon = { if (favourite) Icon(Icons.Filled.Check, null) },
                onClick = {
                    showMenu = false
                    onToggleFavourite()
                }
            )
        }
    }
}

@Composable
fun NoRomFound(message: String = "No ROMS found in directory") {
    Box(
        modifier = Modifier
            .fillMaxSize()
            .padding(16.dp)
    ) {
        Text(
            text = message,
            modifier = Modifier
                .align(Alignment.Center),
            color = Color.DarkGray
        )
    }
}

//@Preview(showBackground = true)
//@Composable
//fun RomInfoCardPreview() {
//    RetroGBmTheme {
//        RomInfoCard("Pokemon - Crystal Version (UE) (V1.1) [C][!].gbc", "13 minutes", "14/03/2024")
//    }
//}

//@Preview(showBackground = true)
//@Composable
//fun BodyContentHasRomsPreview() {
//    RetroGBmTheme {
//        val previewData = ProfileRomData(
//            gameData = mutableListOf(
//                ProfileRomGameData("Pokemon Red", "04/12/2023", "2 hours"),
//                ProfileRomGameData("Legend of Zelda", "04/05/2019", "2 hours 20 minutes"),
//                ProfileRomGameData("Super Mario", "04/12/2021", "95 minutes")
//            )
//        )
//
//        Content(previewData)
//    }
//}

@Preview(showBackground = true)
@Composable
fun BodyContentNoRomsPreview() {
    RetroGBmTheme {
        val previewData = ProfileRomData(
            gameData = mutableListOf()
        )

        Content(previewData)
    }
}