package com.retrogbm.activities

import android.os.Bundle
import android.os.SystemClock
import android.widget.Toast
import androidx.activity.ComponentActivity
import androidx.activity.compose.setContent
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.WindowInsets
import androidx.compose.foundation.layout.WindowInsetsSides
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.only
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawing
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.windowInsetsPadding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.automirrored.filled.ArrowBack
import androidx.compose.material.icons.filled.CheckCircle
import androidx.compose.material.icons.filled.ContentCopy
import androidx.compose.material.icons.filled.Error
import androidx.compose.material3.Button
import androidx.compose.material3.ButtonDefaults
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.Icon
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.OutlinedButton
import androidx.compose.material3.OutlinedTextField
import androidx.compose.material3.Scaffold
import androidx.compose.material3.SegmentedButton
import androidx.compose.material3.SegmentedButtonDefaults
import androidx.compose.material3.SingleChoiceSegmentedButtonRow
import androidx.compose.material3.Surface
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.material3.TopAppBar
import androidx.compose.material3.TopAppBarDefaults
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.collectAsState
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableLongStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.saveable.rememberSaveable
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.platform.LocalClipboardManager
import androidx.compose.ui.platform.LocalContext
import androidx.compose.ui.text.AnnotatedString
import androidx.compose.ui.text.font.FontFamily
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardType
import androidx.compose.ui.res.stringResource
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.retrogbm.LinkSession
import com.retrogbm.LinkState
import com.retrogbm.LinkStatus
import com.retrogbm.R
import com.retrogbm.RecentHost
import com.retrogbm.RetroGBmApp
import com.retrogbm.composables.screenInsets
import com.retrogbm.composables.topBarInsets
import com.retrogbm.joinedLabel
import com.retrogbm.models.Emulator
import com.retrogbm.ui.theme.RetroGBmTheme
import kotlinx.coroutines.delay

// Hosts or joins a link cable session. The screen doesn't own the session,
// so leaving it keeps the link running.
class LinkPlayActivity : ComponentActivity() {
    override fun onCreate(savedInstanceState: Bundle?) {
        super.onCreate(savedInstanceState)

        setContent {
            RetroGBmTheme {
                LinkPlayScreen(onBack = { finish() })
            }
        }
    }
}

private enum class LinkTab { Host, Join }

// Banner colours match the Windows Link Play window
private val BannerWaiting = Color(0xFFFFF4CE)
private val BannerBusy = Color(0xFFE8F1FB)
private val BannerLinked = Color(0xFFDFF6DD)
private val BannerError = Color(0xFFF9DEDC)
private val BannerText = Color(0xFF1D1B20)
private val LinkedGreen = Color(0xFF0F7B0F)
private val ErrorRed = Color(0xFFB3261E)

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun LinkPlayScreen(onBack: () -> Unit) {
    val linkSession = Emulator.emulator.linkSession
    val status by linkSession.status.collectAsState()

    var tab by rememberSaveable { mutableStateOf(if (status.state != LinkState.None && !status.isHost) LinkTab.Join else LinkTab.Host) }
    val recentHosts by RetroGBmApp.getInstance().recentHosts.hosts.collectAsState()

    // Start with the last host joined, ready to join again
    var address by rememberSaveable { mutableStateOf(recentHosts.firstOrNull()?.address ?: "") }

    // A session and its result stay on the tab that started them
    LaunchedEffect(status.state, status.isHost) {
        if (status.state != LinkState.None) {
            tab = if (status.isHost) LinkTab.Host else LinkTab.Join
        }
    }

    val ownState = status.state != LinkState.None && status.isHost == (tab == LinkTab.Host)

    Scaffold(
        contentWindowInsets = screenInsets,
        topBar = {
            TopAppBar(
                windowInsets = topBarInsets,
                colors = TopAppBarDefaults.topAppBarColors(
                    containerColor = Color.Black,
                    titleContentColor = Color.White,
                    navigationIconContentColor = Color.White,
                ),
                title = { Text("Link Play") },
                navigationIcon = {
                    IconButton(onClick = onBack) {
                        Icon(Icons.AutoMirrored.Filled.ArrowBack, contentDescription = "Back")
                    }
                }
            )
        },
        bottomBar = {
            ActionButton(
                status = status,
                tab = tab,
                ownState = ownState,
                address = address,
                linkSession = linkSession,
            )
        }
    ) { innerPadding ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(innerPadding)
                .verticalScroll(rememberScrollState())
                .padding(16.dp),
            verticalArrangement = Arrangement.spacedBy(20.dp)
        ) {
            // The other tab is locked while hosting, joining or linked
            SingleChoiceSegmentedButtonRow(modifier = Modifier.fillMaxWidth()) {
                LinkTab.entries.forEachIndexed { index, item ->
                    SegmentedButton(
                        selected = tab == item,
                        enabled = !status.isActive || tab == item,
                        onClick = { tab = item },
                        shape = SegmentedButtonDefaults.itemShape(index, LinkTab.entries.size),
                    ) {
                        Text(item.name)
                    }
                }
            }

            Text(stringResource(R.string.link_privacy_hint), style = MaterialTheme.typography.bodySmall)

            when {
                status.state == LinkState.Linked -> LinkedContent(status, linkSession)
                tab == LinkTab.Host -> HostContent(status, ownState, linkSession)
                else -> JoinContent(status, ownState, address, recentHosts, onAddressChange = { address = it }, onClearRecent = {
                    RetroGBmApp.getInstance().recentHosts.clear()
                    address = ""
                }, onJoin = {
                    if (address.isNotBlank()) linkSession.join(address.trim())
                })
            }
        }
    }
}

@Composable
private fun ActionButton(status: LinkStatus, tab: LinkTab, ownState: Boolean, address: String, linkSession: LinkSession) {
    val modifier = Modifier
        .fillMaxWidth()
        // Above the keyboard while typing an address
        .windowInsetsPadding(WindowInsets.safeDrawing.only(WindowInsetsSides.Horizontal + WindowInsetsSides.Bottom))
        .padding(start = 16.dp, end = 16.dp, top = 8.dp, bottom = 24.dp)
        .height(48.dp)

    if (status.state == LinkState.Linked) {
        OutlinedButton(
            onClick = { linkSession.disconnect() },
            modifier = modifier,
            colors = ButtonDefaults.outlinedButtonColors(contentColor = MaterialTheme.colorScheme.error),
        ) {
            Text("Disconnect", fontSize = 16.sp)
        }
        return
    }

    val (text, enabled, action) = when {
        tab == LinkTab.Host && status.state == LinkState.Hosting ->
            Triple("Stop hosting", true) { linkSession.disconnect() }
        tab == LinkTab.Host ->
            Triple("Host", true) { linkSession.host() }
        status.state == LinkState.Joining ->
            Triple("Cancel", true) { linkSession.disconnect() }
        else ->
            Triple(if (ownState && status.state == LinkState.Failed) "Try again" else "Join", address.isNotBlank()) {
                linkSession.join(address.trim())
            }
    }

    Button(onClick = action, enabled = enabled, modifier = modifier) {
        Text(text, fontSize = 16.sp)
    }
}

@Composable
private fun Banner(text: String, background: Color, icon: @Composable () -> Unit = {}) {
    Surface(color = background, contentColor = BannerText, shape = RoundedCornerShape(12.dp), modifier = Modifier.fillMaxWidth()) {
        Row(
            modifier = Modifier.padding(horizontal = 16.dp, vertical = 14.dp),
            horizontalArrangement = Arrangement.spacedBy(12.dp),
            verticalAlignment = Alignment.CenterVertically
        ) {
            icon()
            Text(text, fontSize = 16.sp, fontWeight = FontWeight.Medium)
        }
    }
}

@Composable
private fun SmallSpinner(color: Color) {
    CircularProgressIndicator(modifier = Modifier.size(20.dp), strokeWidth = 2.dp, color = color)
}

@Composable
private fun HostContent(status: LinkStatus, ownState: Boolean, linkSession: LinkSession) {
    val context = LocalContext.current
    val clipboard = LocalClipboardManager.current
    val local = remember(status.state) { linkSession.localAddress() }
    val secondary = MaterialTheme.colorScheme.onSurfaceVariant

    when {
        ownState && status.state == LinkState.Hosting ->
            Banner("Waiting for a player to join", BannerWaiting) { SmallSpinner(Color(0xFF9D5D00)) }
        ownState && status.state == LinkState.Lost ->
            Banner("Link lost. ${status.message}", BannerError) { Icon(Icons.Filled.Error, null, tint = ErrorRed) }
        ownState && status.state == LinkState.Failed ->
            Banner(status.message, BannerError) { Icon(Icons.Filled.Error, null, tint = ErrorRed) }
        else ->
            Text("Host a game, then give the other player this phone's address so they can join it.", color = secondary)
    }

    Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
        Text("The other player joins using this address:", fontSize = 14.sp, color = secondary)

        Surface(color = MaterialTheme.colorScheme.surfaceVariant, shape = RoundedCornerShape(12.dp), modifier = Modifier.fillMaxWidth()) {
            Row(
                modifier = Modifier.padding(start = 16.dp, end = 8.dp, top = 8.dp, bottom = 8.dp),
                verticalAlignment = Alignment.CenterVertically,
                horizontalArrangement = Arrangement.SpaceBetween
            ) {
                Text(
                    text = local?.address ?: "No network found",
                    fontFamily = FontFamily.Monospace,
                    fontSize = if (local != null) 28.sp else 18.sp,
                    fontWeight = FontWeight.Medium,
                    modifier = Modifier.weight(1f)
                )
                IconButton(
                    enabled = local != null,
                    onClick = {
                        clipboard.setText(AnnotatedString(local?.address ?: ""))
                        Toast.makeText(context, "Address copied", Toast.LENGTH_SHORT).show()
                    }
                ) {
                    Icon(Icons.Filled.ContentCopy, contentDescription = "Copy address")
                }
            }
        }

        Text(
            text = if (local != null) "Port ${LinkSession.PORT}      Network: ${local.network}" else "Connect to Wi-Fi, or turn on this phone's hotspot, to host.",
            fontSize = 14.sp,
            color = secondary
        )
    }

    Text("Both devices need to be on the same Wi-Fi network. On Windows, the other player opens Options, then Link Play, and uses the Join tab.", fontSize = 14.sp)
    Text("Keep RetroGBm open while you play. The link ends if you stop the game.", fontSize = 14.sp)
}

@Composable
private fun JoinContent(
    status: LinkStatus,
    ownState: Boolean,
    address: String,
    recentHosts: List<RecentHost>,
    onAddressChange: (String) -> Unit,
    onClearRecent: () -> Unit,
    onJoin: () -> Unit,
) {
    val failed = ownState && status.state == LinkState.Failed

    OutlinedTextField(
        value = address,
        onValueChange = onAddressChange,
        label = { Text("Host's IP address") },
        placeholder = { Text("For example 192.168.1.20") },
        supportingText = { Text("Shown on the host's Link Play screen, or in Link Play on Windows.") },
        singleLine = true,
        isError = failed,
        enabled = status.state != LinkState.Joining,
        textStyle = MaterialTheme.typography.bodyLarge.copy(fontFamily = FontFamily.Monospace),
        keyboardOptions = KeyboardOptions(keyboardType = KeyboardType.Decimal, imeAction = ImeAction.Go),
        keyboardActions = KeyboardActions(onGo = { onJoin() }),
        modifier = Modifier.fillMaxWidth()
    )

    when {
        ownState && status.state == LinkState.Joining ->
            Banner("Connecting to ${status.peerAddress}", BannerBusy) { SmallSpinner(MaterialTheme.colorScheme.primary) }

        ownState && status.state == LinkState.Lost ->
            Banner("Link lost. ${status.message}", BannerError) { Icon(Icons.Filled.Error, null, tint = ErrorRed) }

        failed -> Surface(color = BannerError, contentColor = BannerText, shape = RoundedCornerShape(12.dp), modifier = Modifier.fillMaxWidth()) {
            Row(modifier = Modifier.padding(16.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Icon(Icons.Filled.Error, null, tint = ErrorRed)
                Column(verticalArrangement = Arrangement.spacedBy(8.dp)) {
                    Text("Couldn't reach ${status.peerAddress}", fontSize = 16.sp, fontWeight = FontWeight.Medium)
                    Text(status.message, fontSize = 14.sp)

                    // Only worth checking when the address itself was usable
                    if (!status.message.contains("valid")) {
                        Text("Check that:", fontSize = 14.sp)
                        Text("•  The other player is hosting and their screen says Waiting for a player.", fontSize = 14.sp)
                        Text("•  Both devices are on the same Wi-Fi network.", fontSize = 14.sp)
                        Text("•  The address matches the one the host shows.", fontSize = 14.sp)
                    }
                }
            }
        }

        // Recent hosts share the space under the address with the join status. Tapping one fills the address.
        recentHosts.isNotEmpty() -> Column {
            Text("Recent", fontSize = 14.sp, fontWeight = FontWeight.Medium, color = MaterialTheme.colorScheme.onSurfaceVariant, modifier = Modifier.padding(bottom = 4.dp))
            TextButton(onClick = onClearRecent) { Text(stringResource(R.string.clear_recent_hosts)) }
            recentHosts.forEach { host ->
                Surface(
                    onClick = { onAddressChange(host.address) },
                    color = if (host.address == address.trim()) MaterialTheme.colorScheme.surfaceVariant else Color.Transparent,
                    shape = RoundedCornerShape(12.dp),
                    modifier = Modifier.fillMaxWidth()
                ) {
                    Row(
                        modifier = Modifier.height(56.dp).padding(horizontal = 16.dp),
                        verticalAlignment = Alignment.CenterVertically,
                        horizontalArrangement = Arrangement.SpaceBetween
                    ) {
                        Text(host.address, fontFamily = FontFamily.Monospace, fontSize = 16.sp)
                        Text(host.joinedLabel(), fontSize = 14.sp, color = MaterialTheme.colorScheme.onSurfaceVariant)
                    }
                }
            }
        }
    }
}

@Composable
private fun LinkedContent(status: LinkStatus, linkSession: LinkSession) {
    // Linked for and bytes exchanged tick over once a second
    var now by remember { mutableLongStateOf(SystemClock.elapsedRealtime()) }
    var bytes by remember { mutableLongStateOf(linkSession.bytesExchanged) }
    LaunchedEffect(Unit) {
        while (true) {
            now = SystemClock.elapsedRealtime()
            bytes = linkSession.bytesExchanged
            delay(1000)
        }
    }

    val minutes = (now - status.linkedSince) / 60_000
    val linkedFor = when {
        minutes < 1 -> "Less than a minute"
        minutes < 60 -> "$minutes min"
        else -> "${minutes / 60} h ${minutes % 60} min"
    }

    val shownAddress = if (status.isHost) linkSession.localAddress()?.address ?: "This phone" else status.peerAddress

    Banner("Linked with ${status.peerAddress}", BannerLinked) { Icon(Icons.Filled.CheckCircle, null, tint = LinkedGreen) }

    Surface(color = MaterialTheme.colorScheme.surfaceVariant, shape = RoundedCornerShape(12.dp), modifier = Modifier.fillMaxWidth()) {
        Column(modifier = Modifier.padding(16.dp), verticalArrangement = Arrangement.spacedBy(16.dp)) {
            Row {
                Detail("This phone", if (status.isHost) "Hosting" else "Joined", Modifier.weight(1f))
                Detail("Linked for", linkedFor, Modifier.weight(1f))
            }
            Row {
                Detail(if (status.isHost) "Address" else "Host's address", "$shownAddress:${LinkSession.PORT}", Modifier.weight(1f), monospace = true)
                Detail("Bytes exchanged", "%,d".format(bytes), Modifier.weight(1f))
            }
        }
    }

    Text(
        text = "Start the trade or battle from the link menu in both games. " +
            (if (status.isHost) "Join" else "Host") + " is locked until you disconnect.",
        fontSize = 14.sp
    )
}

@Composable
private fun Detail(label: String, value: String, modifier: Modifier = Modifier, monospace: Boolean = false) {
    Column(modifier = modifier, verticalArrangement = Arrangement.spacedBy(4.dp)) {
        Text(label, fontSize = 12.sp, color = MaterialTheme.colorScheme.onSurfaceVariant)
        Text(value, fontSize = if (monospace) 14.sp else 16.sp, fontFamily = if (monospace) FontFamily.Monospace else FontFamily.Default)
    }
}
