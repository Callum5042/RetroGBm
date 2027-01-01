package com.retrogbm.activities

import android.app.Activity
import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.ExperimentalFoundationApi
import androidx.compose.foundation.combinedClickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.Add
import androidx.compose.material.icons.filled.DeleteForever
import androidx.compose.material.icons.filled.Edit
import androidx.compose.material3.Button
import androidx.compose.material3.Checkbox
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
import androidx.compose.ui.window.Dialog
import com.retrogbm.CheatCode
import com.retrogbm.R
import com.retrogbm.composables.screenInsets
import com.retrogbm.composables.topBarInsets
import com.retrogbm.models.Emulator
import com.retrogbm.ui.theme.RetroGBmTheme
import java.util.UUID

class CheatsActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        cheats = Emulator.emulator.getCheatCodes()
            .map { cheat->
                CheatCodeItem(
                    id = UUID.randomUUID().toString(),
                    name = cheat.name,
                    code = cheat.code,
                    enabled = cheat.enabled
                )
            }
            .toMutableStateList()

        setContent {
            RetroGBmTheme {
                Content()
            }
        }
    }

    private fun toCheatCodeList(): Array<CheatCode> {
        return cheats
            .map { cheat ->
                CheatCode(
                    name = cheat.name,
                    code = cheat.code,
                    enabled = cheat.enabled
                )
            }
            .toTypedArray()
    }

    data class CheatCodeItem(
        val id: String,
        var name: String,
        var code: Array<String>,
        var enabled: Boolean
    )

    private lateinit var cheats: MutableList<CheatCodeItem>

    @Composable
    fun DeleteDialog(title: String,
                     onCancel: () -> Unit,
                     onConfirm: () -> Unit) {
        Dialog(onDismissRequest = {
            onCancel()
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

                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.End
                    ) {
                        TextButton(onClick = {
                            onCancel()
                        }) {
                            Text("Cancel")
                        }

                        Spacer(modifier = Modifier.width(8.dp))

                        Button(onClick = {
                            onConfirm()
                        }) {
                            Text("OK")
                        }
                    }
                }
            }
        }
    }

    @Composable
    fun CheatFormDialog(title: String,
                        cheatName: String,
                        cheatCode: String,
                        cheatIndex: Int,
                        onCancel: () -> Unit,
                        onConfirm: (name: String, code: String) -> Unit
                        ) {

        var cheatNameInput by remember { mutableStateOf(cheatName) }
        var cheatCodeInput by remember { mutableStateOf(cheatCode) }

        // GBA codes are checked as they're typed. The Game Boy's aren't yet.
        val isGba = Emulator.emulator.isGba
        val codeError = Emulator.emulator.validateCheatCodes(cheatCodeInput, cheatIndex)

        Dialog(onDismissRequest = {
            onCancel()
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
                        value = cheatNameInput,
                        onValueChange = { cheatNameInput = it },
                        label = { Text("Cheat Name") },
                        singleLine = true
                    )

                    OutlinedTextField(
                        value = cheatCodeInput,
                        onValueChange = { cheatCodeInput = it },
                        label = { Text("Cheat Code") },
                        placeholder = {
                            Text(
                                if (isGba) "GameShark or Action Replay, one per line\ne.g. 1A2B3C4D 5E6F7A8B"
                                else "GameShark or Game Genie, one per line\ne.g. 01FF47D3 or 00A-17B-C49"
                            )
                        },
                        isError = codeError != null && cheatCodeInput.isNotBlank(),
                        supportingText = if (codeError != null && cheatCodeInput.isNotBlank()) {
                            { Text(codeError) }
                        } else null,
                        modifier = Modifier.height(if (isGba) 130.dp else 100.dp),
                        maxLines = 5
                    )

                    Row(
                        modifier = Modifier.fillMaxWidth(),
                        horizontalArrangement = Arrangement.End
                    ) {
                        TextButton(onClick = {
                            onCancel()
                        }) {
                            Text("Cancel")
                        }

                        Spacer(modifier = Modifier.width(8.dp))

                        Button(
                            enabled = codeError == null,
                            onClick = {
                                onConfirm(cheatNameInput, cheatCodeInput)
                            }
                        ) {
                            Text("OK")
                        }
                    }
                }
            }
        }
    }

    @Composable
    fun NoCheatsFound() {
        Box(
            modifier = Modifier
                .fillMaxSize()
                .padding(16.dp)
        ) {
            Text(
                text = "No cheats for this game yet\nTap + to add one",
                modifier = Modifier.align(Alignment.Center),
                color = MaterialTheme.colorScheme.onSurfaceVariant,
                textAlign = TextAlign.Center
            )
        }
    }

    @OptIn(ExperimentalMaterial3Api::class, ExperimentalFoundationApi::class)
    @Composable
    fun Content() {

        val context = LocalContext.current as? Activity

        var showAddDialog by remember { mutableStateOf(false) }

        if (showAddDialog) {
            CheatFormDialog(
                title = "Add Cheat",
                cheatName = "",
                cheatCode = "",
                cheatIndex = cheats.size,
                onCancel = { showAddDialog = false },
                onConfirm = { name, code ->
                    showAddDialog = false

                    cheats.add(
                        CheatCodeItem(
                            id = UUID.randomUUID().toString(),
                            name = name,
                            code = code.split("\n").toTypedArray(),
                            enabled = false
                        )
                    )

                    Emulator.emulator.setCheatCodes(toCheatCodeList())
                }
            )
        }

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
                        Text("Cheats")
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
                        IconButton(onClick = {
                            showAddDialog = true
                        }) {
                            Icon(
                                imageVector = Icons.Filled.Add,
                                contentDescription = "Add cheat"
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

                if (cheats.isEmpty()) {
                    NoCheatsFound()
                    return@Column
                }

                LazyColumn(
                    modifier = Modifier
                        .fillMaxSize()
                ) {
                    items(
                        items = cheats,
                        key = { it.id }
                    ) { item ->

                        var checked by remember { mutableStateOf(item.enabled) }
                        var showContextMenu by remember { mutableStateOf(false) }

                        Box(
                            modifier = Modifier.fillMaxWidth(),
                            contentAlignment = Alignment.BottomEnd
                        ) {
                            Column(
                                modifier = Modifier
                                    .padding(horizontal = 0.dp)
                                    .combinedClickable(
                                        onClick = {
                                            checked = !checked
                                            item.enabled = checked
                                            Emulator.emulator.setCheatCodes(toCheatCodeList())
                                        },
                                        onLongClick = {
                                            showContextMenu = true
                                        }
                                    )
                            ) {

                                Row(
                                    modifier = Modifier
                                        .padding(horizontal = 8.dp, vertical = 8.dp)
                                        .fillMaxWidth(),
                                    verticalAlignment = Alignment.CenterVertically
                                ) {
                                    Checkbox(
                                        checked = checked,
                                        onCheckedChange = null
                                    )
                                    Text(
                                        modifier = Modifier
                                            .padding(start = 8.dp),
                                        text = item.name
                                    )
                                }
                            }

                            var showUpdateDialog by remember { mutableStateOf(false) }
                            if (showUpdateDialog) {
                                CheatFormDialog(
                                    title = "Update Cheat",
                                    cheatName = item.name,
                                    cheatCode = item.code.joinToString("\n"),
                                    cheatIndex = cheats.indexOf(item),
                                    onCancel = { showUpdateDialog = false },
                                    onConfirm = { name, code ->
                                        showUpdateDialog = false

                                        item.name = name
                                        item.code = code.split("\n").toTypedArray()

                                        Emulator.emulator.setCheatCodes(toCheatCodeList())
                                    }
                                )
                            }

                            var showDeleteDialog by remember { mutableStateOf(false) }
                            if (showDeleteDialog) {
                                DeleteDialog(
                                    title = "Delete Cheat",
                                    onCancel = {
                                        showDeleteDialog = false
                                    },
                                    onConfirm = {
                                        showDeleteDialog = false
                                        if (cheats.remove(item)) {
                                            Emulator.emulator.setCheatCodes(toCheatCodeList())
                                        }
                                    })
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
                                            text = { Text("Update") },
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

                        HorizontalDivider(
                            color = Color.Gray,
                            thickness = 1.dp,
                            modifier = Modifier.padding(vertical = 0.dp)
                        )
                    }
                }
            }
        }
    }
}
