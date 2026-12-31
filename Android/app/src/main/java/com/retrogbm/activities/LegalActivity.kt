package com.retrogbm.activities

import android.os.Bundle
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.lazy.LazyColumn
import androidx.compose.foundation.lazy.items
import androidx.compose.foundation.text.selection.SelectionContainer
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.Scaffold
import androidx.compose.material3.Text
import androidx.compose.material3.TopAppBar
import androidx.compose.ui.Modifier
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import com.retrogbm.R
import com.retrogbm.ui.theme.RetroGBmTheme

// Offline, selectable text. No WebView, network request or JavaScript.
class LegalActivity : ComponentActivity() {
    companion object { const val EXTRA_LICENCES = "show_licences" }

    @OptIn(ExperimentalMaterial3Api::class)
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)
        val licences = intent.getBooleanExtra(EXTRA_LICENCES, false)
        val asset = if (licences) "notices" else "privacy"
        val paragraphs = assets.open("legal/$asset.txt").bufferedReader(Charsets.UTF_8)
            .use { it.readText().trim().split(Regex("\\n\\s*\\n")) }
        setContent {
            RetroGBmTheme {
                Scaffold(topBar = {
                    TopAppBar(
                        title = { Text(stringResource(if (licences) R.string.open_source_notices else R.string.privacy_policy)) },
                        navigationIcon = {
                            IconButton(onClick = { finish() }) {
                                Icon(Icons.AutoMirrored.Filled.ArrowBack, stringResource(R.string.back))
                            }
                        }
                    )
                }) { padding ->
                    LazyColumn(Modifier.fillMaxSize().padding(padding)) {
                        items(paragraphs) { paragraph ->
                            SelectionContainer {
                                Text(paragraph, Modifier.padding(horizontal = 16.dp, vertical = 6.dp))
                            }
                        }
                    }
                }
            }
        }
    }
}
