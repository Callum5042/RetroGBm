package com.retrogbm.backup

import android.content.Context
import android.net.Uri
import android.os.Environment
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.material3.AlertDialog
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.platform.LocalContext
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import kotlinx.coroutines.CancellationException
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.launch
import kotlinx.coroutines.withContext
import java.io.IOException

data class TransferStatus(val busy: Boolean = false, val message: String = "")

class SaveTransferModel : ViewModel() {
    private val mutableStatus = MutableStateFlow(TransferStatus())
    val status = mutableStatus.asStateFlow()

    fun dismiss() { if (!mutableStatus.value.busy) mutableStatus.value = TransferStatus() }

    fun transfer(context: Context, uri: Uri, exporting: Boolean) {
        if (mutableStatus.value.busy) return
        mutableStatus.value = TransferStatus(true, if (exporting) "Exporting saves…" else "Checking and importing saves…")
        val app = context.applicationContext
        viewModelScope.launch {
            val result = try {
                withContext(Dispatchers.IO) {
                    val docs = app.getExternalFilesDir(Environment.DIRECTORY_DOCUMENTS)?.toPath()
                        ?: throw IOException("App storage is unavailable")
                    if (exporting) {
                        val count = app.contentResolver.openOutputStream(uri, "wt")?.use {
                            SaveArchive.exportTo(docs, it)
                        } ?: throw IOException("Could not open the selected document")
                        "Exported $count save file(s). Keep this backup outside the RetroGBm app folder."
                    } else {
                        val r = app.contentResolver.openInputStream(uri)?.use {
                            SaveArchive.importFrom(docs, it)
                        } ?: throw IOException("Could not open the selected backup")
                        "Imported ${r.added} save file(s); ${r.unchanged} identical file(s) were already present."
                    }
                }
            } catch (e: CancellationException) {
                throw e
            } catch (e: Exception) {
                val verb = if (exporting) "Export" else "Import"
                "$verb failed: ${e.localizedMessage ?: "Storage access failed"}"
            }
            mutableStatus.value = TransferStatus(message = result)
        }
    }
}

internal data class TransferActions(val exportSaves: () -> Unit, val importSaves: () -> Unit)

@Composable
internal fun rememberTransferActions(model: SaveTransferModel): TransferActions {
    val context = LocalContext.current
    val status by model.status.collectAsState()
    var confirm by rememberSaveable { mutableStateOf<String?>(null) }
    val create = rememberLauncherForActivityResult(ActivityResultContracts.CreateDocument("application/zip")) { uri ->
        if (uri != null) model.transfer(context, uri, true)
    }
    val open = rememberLauncherForActivityResult(ActivityResultContracts.OpenDocument()) { uri ->
        if (uri != null) model.transfer(context, uri, false)
    }
    if (status.message.isNotEmpty()) {
        AlertDialog(
            onDismissRequest = model::dismiss,
            title = { Text("Save transfer") },
            text = { Text(status.message) },
            confirmButton = { if (!status.busy) TextButton(onClick = model::dismiss) { Text("OK") } }
        )
    } else if (confirm != null) {
        val exporting = confirm == "export"
        AlertDialog(
            onDismissRequest = { confirm = null },
            title = { Text(if (exporting) "Export game saves?" else "Import your save backup?") },
            text = {
                Text(if (exporting)
                    "Choose somewhere outside RetroGBm, such as Downloads. The ZIP contains battery saves and save states, not games, cheats, settings or play history."
                else
                    "Choose a backup you created. Existing saves are never overwritten. If the backup conflicts with local progress, nothing is imported.")
            },
            confirmButton = {
                TextButton(onClick = {
                    confirm = null
                    if (exporting) create.launch("RetroGBm-saves.zip")
                    else open.launch(arrayOf("application/zip", "application/x-zip-compressed", "application/octet-stream"))
                }) { Text("Choose file") }
            },
            dismissButton = { TextButton(onClick = { confirm = null }) { Text("Cancel") } }
        )
    }
    return TransferActions({ confirm = "export" }, { confirm = "import" })
}
