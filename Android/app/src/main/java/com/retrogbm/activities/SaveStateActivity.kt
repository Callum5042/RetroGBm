package com.retrogbm.activities

import android.app.Activity
import android.content.Intent
import android.os.Bundle
import android.os.Environment
import android.util.Log
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.horizontalScroll
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.DeleteForever
import androidx.compose.material.icons.filled.Edit
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Button
import androidx.compose.material3.DropdownMenu
import androidx.compose.material3.DropdownMenuItem
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.HorizontalDivider
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.setValue
import androidx.compose.runtime.toMutableStateList
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.text.style.TextAlign
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import androidx.compose.ui.window.Dialog
import com.retrogbm.R
import com.retrogbm.composables.screenInsets
import com.retrogbm.composables.topBarInsets
import com.retrogbm.ui.theme.RetroGBmTheme
import com.retrogbm.utilities.SaveStateType
import com.retrogbm.utilities.TimeFormatter
import java.io.File
import java.nio.ByteBuffer
import java.nio.ByteOrder
import java.time.Instant
import java.time.ZoneId
import java.time.format.DateTimeFormatter
import java.util.Locale
import kotlin.time.Duration.Companion.seconds

// Structure to hold the parsed header data
data class SaveStateHeader(
    val identifier: String,
    val version: Int,
    val dateCreated: Long,
    val dateModified: Long,
    val timePlayed: Double,
    val reserved: ByteArray)

fun readSaveStateHeader(file: File): SaveStateHeader {

    // Read the entire file into a byte array
    val bytes = file.readBytes()

    // Create a ByteBuffer with the file's data
    val buffer = ByteBuffer.wrap(bytes)
    buffer.order(ByteOrder.LITTLE_ENDIAN)  // Match C++'s typical default

    // Read the identifier (8 bytes)
    val identifierBytes = ByteArray(8)
    buffer.get(identifierBytes)
    val identifier = String(identifierBytes)

    // Read the version (4 bytes)
    val version = buffer.int

    // Read the date_created (8 bytes)
    val dateCreated = buffer.long

    // Read the date_modified (8 bytes)
    val dateModified = buffer.long

    // Read the time_played (8 bytes, double)
    val timePlayed = buffer.double

    // Read the reserved space (28 bytes)
    val reserved = ByteArray(28)
    buffer.get(reserved)

    return SaveStateHeader(
        identifier = identifier,
        version = version,
        dateCreated = dateCreated,
        dateModified = dateModified,
        timePlayed = timePlayed,
        reserved = reserved
    )
}

fun formatDateModified(dateModified: Long): String {
    // Convert seconds since epoch to Instant
    val instant = Instant.ofEpochSecond(dateModified)
    // Convert Instant to local date (assuming system's default time zone)
    val localDate = instant.atZone(ZoneId.systemDefault()).toLocalDate()
    // Format the date as "yyyy/MM/dd"
    val formatter = DateTimeFormatter.ofPattern("dd/MM/yyyy", Locale.ENGLISH)
    return localDate.format(formatter)
}

fun formatTimePlayed(timePlayed: Double): String {
    val timeFormatter = TimeFormatter()
    return timeFormatter.formatTimePlayed(timePlayed.seconds)
}

class SaveStateActivity : ComponentActivity() {

    private var stateType: SaveStateType = SaveStateType.Save

    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        // Get passed value
        val romFileName = intent.getStringExtra("RomFileName")
        stateType = intent.getSerializableExtra("StateType") as SaveStateType

        // Values
        val absolutePath = getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS)?.absolutePath
        val saveStatePath = absolutePath?.let { "$it/SaveStates/$romFileName/" }

        val folder = saveStatePath?.let { File(it) }
        // Only regular .state files; ignore subfolders and anything else in the folder
        val files = folder?.listFiles { file -> file.isFile && file.extension.equals("state", ignoreCase = true) }

        val saveStateData = mutableListOf<SaveStateData>()
        files?.forEach { file ->
            val data = try {
                readSaveStateHeader(file)
            } catch (e: Exception) {
                Log.w("Retro", "Skipping unreadable save state: ${file.name}", e)
                return@forEach
            }

            // Format the date modified
            val dateModifiedStr = formatDateModified(data.dateModified)

            // Format the time played
            val timePlayedStr = formatTimePlayed(data.timePlayed)

            saveStateData.add(SaveStateData(file.nameWithoutExtension, dateModifiedStr, timePlayedStr, stateType))
        }

        setContent {
            RetroGBmTheme {
                Content(
                    saveStateData,
                    saveStateType = stateType,
                    onUpdate = { oldPath, path ->
                        val file = File("$saveStatePath/$oldPath.state")
                        val newFile = File("$saveStatePath/$path.state")
                        val result = file.renameTo(newFile)

                        if (result) {
                            Log.i("Retro", "Renamed SaveState")

                        } else {
                            Log.i("Retro", "Renamed SaveState FAILED")
                        }
                    },
                    onDelete = { path ->
                        val file = File("$saveStatePath/$path.state")
                        file.delete()
                    }
                )
            }
        }
    }
}

data class SaveStateData(val slot: String, val dateModified: String, val timePlayed: String, val type: SaveStateType)

// Not allowed in a file name on Android or Windows, as each save state is a file named after it
private const val InvalidNameCharacters = "/\\:*?\"<>|"

// Why a save state can't have this name, or null when it can. takenNames are the other save states
private fun getNameError(name: String, takenNames: List<String>): String? = when {
    name.isEmpty() -> "Enter a name"
    name.length > 50 -> "Use a shorter name"
    name.any { it in InvalidNameCharacters } || name.startsWith(".") -> "Names can't use $InvalidNameCharacters or start with a dot"
    // Windows and most phones see these as the same file
    takenNames.any { it.equals(name, ignoreCase = true) } -> "There is already a save state with this name"
    else -> null
}

// "Save 1", or the first number that isn't used yet
private fun getNewName(takenNames: List<String>): String =
    generateSequence(1) { it + 1 }.map { "Save $it" }.first { getNameError(it, takenNames) == null }

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun InputDialog(
    title: String,
    value: String,
    takenNames: List<String>,
    confirmText: String,
    onDismiss: () -> Unit,
    onConfirm: (String) -> Unit
) {
    var text by remember { mutableStateOf(value) }
    val name = text.trim()
    val error = getNameError(name, takenNames)

    Dialog(onDismissRequest = {
        onDismiss()
    }) {
        Surface(
            shape = RoundedCornerShape(8.dp),
            color = MaterialTheme.colorScheme.surface,
            tonalElevation = 8.dp
        ) {
            Column(
                modifier = Modifier
                    .padding(16.dp)
                    .width(300.dp),
                verticalArrangement = Arrangement.spacedBy(8.dp)
            ) {
                Text(title, style = MaterialTheme.typography.titleMedium)

                OutlinedTextField(
                    value = text,
                    onValueChange = { text = it },
                    label = { Text("Name") },
                    singleLine = true,
                    isError = error != null,
                    supportingText = error?.let { { Text(it) } }
                )

                Row(
                    modifier = Modifier.fillMaxWidth(),
                    horizontalArrangement = Arrangement.End
                ) {
                    TextButton(onClick = {
                        onDismiss()
                    }) {
                        Text("Cancel")
                    }

                    Spacer(modifier = Modifier.width(8.dp))

                    Button(
                        enabled = error == null,
                        onClick = { onConfirm(name) }
                    ) {
                        Text(confirmText)
                    }
                }
            }
        }
    }
}

@Composable
fun NoSaveStatesFound(saveStateType: SaveStateType) {
    val text = when (saveStateType) {
        SaveStateType.Save -> "No save states for this game yet\nTap + to save one"
        else -> "No save states for this game yet"
    }

    Box(
        modifier = Modifier
            .fillMaxSize()
            .padding(16.dp)
    ) {
        Text(
            text = text,
            modifier = Modifier.align(Alignment.Center),
            color = MaterialTheme.colorScheme.onSurfaceVariant,
            textAlign = TextAlign.Center
        )
    }
}

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun Content(
    saveStateData: MutableList<SaveStateData>, saveStateType: SaveStateType,
    onUpdate: (oldPath: String, path: String) -> Unit,
    onDelete: (path: String) -> Unit
) {

    val saveStates = remember { saveStateData.toMutableStateList() }

    // TODO: Once everything is on Jetpack Compose, this then might work...
    // val navController = rememberNavController()
    val context = LocalContext.current as? Activity

    var showDialog by remember { mutableStateOf(false) }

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
                    Text(stringResource(id = if (saveStateType == SaveStateType.Save) R.string.save_state else R.string.load_state))
                },
                navigationIcon = {
                    IconButton(onClick = {
                        context?.finish()
                    }) {
                        Icon(
                            imageVector = Icons.AutoMirrored.Filled.ArrowBack,
                            contentDescription = stringResource(id = R.string.back)
                        )
                    }
                },
                actions = {
                    if (saveStateType == SaveStateType.Save) {
                        IconButton(onClick = { showDialog = true }) {
                            Icon(
                                imageVector = Icons.Filled.Add,
                                contentDescription = "New save state"
                            )
                        }
                    }
                }
            )
        },
    ) { innerPadding ->
        Column(
            modifier = Modifier
                .fillMaxSize() // Ensure system bars are handled properly
                .padding(innerPadding)  // Adjust padding if needed
        ) {
            if (saveStates.isEmpty()) {
                NoSaveStatesFound(saveStateType)
            } else LazyColumn(
                modifier = Modifier
                    .fillMaxSize()
            ) {
                // By name, so an open dialog stays with its save state when another is deleted
                items(items = saveStates, key = { it.slot }) { item ->
                    SaveStateSlotCard(
                        SaveStateData(item.slot, item.dateModified, item.timePlayed, saveStateType),
                        takenNames = saveStates.map { it.slot } - item.slot,
                        onUpdate = { oldPath, path ->
                            saveStates[saveStates.indexOf(item)] = item.copy(slot = path)
                            onUpdate(oldPath, path)
                        },
                        onDelete = {
                            saveStates.remove(item)
                            onDelete(it)
                        }
                    )
                    HorizontalDivider(
                        color = Color.Gray, // Color of the border
                        thickness = 1.dp,   // Thickness of the border
                        modifier = Modifier.padding(vertical = 0.dp)
                    )
                }
            }

            if (showDialog) {
                val names = saveStates.map { it.slot }
                InputDialog(
                    title = "New Save State",
                    value = getNewName(names),
                    takenNames = names,
                    confirmText = "Save",
                    onDismiss = { showDialog = false },
                    onConfirm = { name ->
                        showDialog = false
                        context?.finishWithSlot(name, SaveStateType.Save)
                    }
                )
            }
        }
    }
}

// Goes back to the game, which saves to the slot or loads from it
private fun Activity.finishWithSlot(slot: String, type: SaveStateType) {
    val resultIntent = Intent().apply {
        putExtra("Slot", slot)
        putExtra("StateType", type)
    }
    setResult(Activity.RESULT_OK, resultIntent)
    finish()
}

@OptIn(ExperimentalFoundationApi::class)
@Composable
fun SaveStateSlotCard(data: SaveStateData, takenNames: List<String>, onUpdate: (oldPath: String, path: String) -> Unit, onDelete: (path: String) -> Unit) {
    val context = LocalContext.current as? Activity
    val titleColor = MaterialTheme.colorScheme.onSurface
    val subtitleColor = MaterialTheme.colorScheme.onSurface.copy(alpha = 0.7f)

    val title = data.slot
    val time = data.timePlayed
    val date = data.dateModified

    var showContextMenu by remember { mutableStateOf(false) }
    var showUpdateDialog by remember { mutableStateOf(false) }
    var showDeleteDialog by remember { mutableStateOf(false) }

    if (showUpdateDialog) {
        InputDialog(
            title = "Rename Save State",
            value = title,
            takenNames = takenNames,
            confirmText = "Rename",
            onDismiss = { showUpdateDialog = false },
            onConfirm = {
                showUpdateDialog = false
                onUpdate(data.slot, it)
            },
        )
    }

    if (showDeleteDialog) {
        AlertDialog(
            onDismissRequest = {
                showDeleteDialog = false
            },
//            icon = {
//                Icon(Icons.Filled.Dangerous, null)
//            },
            title = { Text("Delete Save State") },
            text = {
                Text("\"$title\" will be deleted. This can't be undone.")
            },
            confirmButton = {
                TextButton(onClick = {
                    showDeleteDialog = false
                    onDelete(title)
                }) {
                    Text("Delete")
                }
            },
            dismissButton = {
                TextButton(onClick = {
                    showDeleteDialog = false
                }) {
                    Text("Cancel")
                }
            }
        )
    }

    Box(
        modifier = Modifier.fillMaxWidth(), // Ensure full width to help with positioning
        contentAlignment = Alignment.BottomEnd // Aligns the menu to the bottom-right
    ) {
        Column(
            modifier = Modifier
                .padding(horizontal = 0.dp)
                .combinedClickable(
                    onClick = {
                        context?.finishWithSlot(data.slot, data.type)
                    },
                    onLongClick = {
                        showContextMenu = true
                    }
                )
        ) {
            Text(
                text = title,
                modifier = Modifier
                    .padding(horizontal = 8.dp)
                    .fillMaxWidth()
                    .horizontalScroll(rememberScrollState()),
                color = titleColor
            )
            Row(
                modifier = Modifier
                    .padding(horizontal = 8.dp)
                    .fillMaxWidth(),
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Text(
                    text = time,
                    color = subtitleColor,
                    fontSize = 12.sp
                )
                Text(
                    text = date,
                    color = subtitleColor,
                    fontSize = 12.sp
                )
            }
        }

        if (showContextMenu) {
            Box(
                modifier = Modifier.padding(8.dp),
                contentAlignment = Alignment.BottomEnd
            ) {
                DropdownMenu(
                    expanded = showContextMenu,
                    onDismissRequest = { showContextMenu = false },
                    modifier = Modifier
                        .align(Alignment.BottomEnd)
                ) {
                    DropdownMenuItem(
                        text = { Text("Rename") },
                        leadingIcon = { Icon(Icons.Filled.Edit, null) },
                        onClick = {
                            showContextMenu = false
                            showUpdateDialog = true
                        }
                    )
                    HorizontalDivider()
                    DropdownMenuItem(
                        text = { Text("Delete") },
                        leadingIcon = { Icon(Icons.Filled.DeleteForever, null) },
                        onClick = {
                            showContextMenu = false
                            showDeleteDialog = true
                        }
                    )
                }
            }
        }
    }
}

//@Preview(showBackground = true)
//@Composable
//fun PreviewContent() {
//    val saveStateData = mutableListOf(
//        SaveStateData("Slot 1", "04/12/2023", "2 hours 15 minutes", SaveStateType.Save),
//        SaveStateData("Slot 2", "04/05/2019", "26.4 hours", SaveStateType.Save),
//        SaveStateData("Slot 3", "04/12/2021", "26.4 hours", SaveStateType.Save)
//    )
//
//    RetroGBmTheme {
//        Content(saveStateData, SaveStateType.Save)
//    }
//}

//@Preview(showBackground = true)
//@Composable
//fun PreviewMessageCard() {
//    RetroGBmTheme {
//        SaveStateSlotCard(
//            data = SaveStateData("Slot 1", "2024/08/20", "26.4 hours", SaveStateType.Save)
//        )
//    }
//}
