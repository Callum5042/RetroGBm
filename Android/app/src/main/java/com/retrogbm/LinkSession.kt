package com.retrogbm

import android.os.SystemClock
import android.util.Log
import com.retrogbm.models.Emulator
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.io.BufferedInputStream
import java.io.DataInputStream
import java.io.IOException
import java.net.BindException
import java.net.ConnectException
import java.net.Inet4Address
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.ServerSocket
import java.net.Socket
import java.net.SocketTimeoutException
import java.net.UnknownHostException
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import java.util.concurrent.atomic.AtomicLong
import kotlin.concurrent.thread

// The same states as the Windows build
enum class LinkState {
    None,     // Not hosting or joining
    Hosting,  // Waiting for a player to join
    Joining,  // Connecting to a host
    Linked,   // Exchanging data with the other player
    Lost,     // Was linked, then the other player left
    Failed,   // Hosting or joining could not start
}

data class LinkStatus(
    val state: LinkState = LinkState.None,
    val isHost: Boolean = false,
    val peerAddress: String = "",
    val message: String = "",
    // SystemClock.elapsedRealtime() when the link started
    val linkedSince: Long = 0L,
) {
    // Hosting, joining or linked
    val isActive get() = state == LinkState.Hosting || state == LinkState.Joining || state == LinkState.Linked
}

data class LocalAddress(val address: String, val network: String)

// Link cable over TCP. Each serial byte is sent as two bytes, 0xFF then the data byte,
// the same framing the Windows build uses, so Android and Windows can link either way round.
class LinkSession {

    companion object {
        const val PORT = 54000
        private const val CONNECT_TIMEOUT_MS = 5000
        private const val TAG = "LinkSession"
    }

    private val _status = MutableStateFlow(LinkStatus())
    val status = _status.asStateFlow()

    // Serial bytes sent and received in the current session
    private val bytes = AtomicLong(0)
    val bytesExchanged get() = bytes.get()

    private val lock = Any()

    // Bumped whenever a session starts or stops, so threads from an older session can tell
    // they are stale and leave the current state alone
    private var generation = 0

    private var socket: Socket? = null
    private var serverSocket: ServerSocket? = null
    private var writer: ExecutorService? = null

    // Called with the host's address when this device joins one, for the recent hosts list
    var onJoined: ((String) -> Unit)? = null

    // Listen for one player to join, as the Windows host does
    fun host() {
        val gen = begin(LinkStatus(LinkState.Hosting, isHost = true))

        thread(name = "LinkHost") {
            val server = try {
                ServerSocket().apply {
                    reuseAddress = true
                    bind(InetSocketAddress(PORT))
                }
            } catch (e: IOException) {
                Log.w(TAG, "Failed to listen on port $PORT", e)
                val reason = if (e is BindException) {
                    "Port $PORT is already in use. Another app may be hosting."
                } else {
                    "Could not open port $PORT."
                }
                end(gen, LinkState.Failed, reason)
                return@thread
            }

            synchronized(lock) {
                if (gen != generation) {
                    server.close()
                    return@thread
                }

                serverSocket = server
            }

            val peer = try {
                server.accept()
            } catch (e: IOException) {
                // Usually hosting was stopped, which makes this a no-op
                end(gen, LinkState.Failed, "Hosting stopped unexpectedly.")
                return@thread
            }

            // Only one player can link, so stop listening
            synchronized(lock) {
                if (serverSocket === server) serverSocket = null
            }
            server.close()

            attach(peer, gen, peer.inetAddress.hostAddress ?: "")
        }
    }

    fun join(address: String) {
        val gen = begin(LinkStatus(LinkState.Joining, isHost = false, peerAddress = address))

        val s = Socket()
        synchronized(lock) { socket = s }

        thread(name = "LinkJoin") {
            try {
                s.connect(InetSocketAddress(address, PORT), CONNECT_TIMEOUT_MS)
            } catch (e: Exception) {
                Log.w(TAG, "Failed to connect (${e.javaClass.simpleName})")
                val reason = when (e) {
                    is SocketTimeoutException -> "No answer after ${CONNECT_TIMEOUT_MS / 1000} seconds."
                    is ConnectException -> "The address answered, but nothing is hosting there."
                    is UnknownHostException, is IllegalArgumentException -> "That isn't a valid IP address."
                    else -> "Could not connect."
                }
                end(gen, LinkState.Failed, reason)
                return@thread
            }

            attach(s, gen, address)
        }
    }

    fun disconnect() {
        begin(LinkStatus())
    }

    fun sendData(data: Byte) {
        val (s, exec) = synchronized(lock) { socket to writer }
        if (s == null || exec == null) return

        try {
            exec.execute {
                try {
                    s.getOutputStream().write(byteArrayOf(0xFF.toByte(), data))
                    bytes.incrementAndGet()
                } catch (e: IOException) {
                    Log.w(TAG, "Failed to send link data", e)
                }
            }
        } catch (e: RejectedExecutionException) {
            // Session closed while the emulator was sending
        }
    }

    // Close whatever session is open and start a new generation
    private fun begin(status: LinkStatus): Int {
        synchronized(lock) {
            closeLocked()
            bytes.set(0)
            _status.value = status
            generation++
            return generation
        }
    }

    // Close the session if it is still the current one, keeping its role and address
    private fun end(gen: Int, state: LinkState, message: String) {
        synchronized(lock) {
            if (gen != generation) return
            closeLocked()
            _status.value = _status.value.copy(state = state, message = message)
        }
    }

    private fun closeLocked() {
        try {
            serverSocket?.close()
        } catch (e: IOException) {
            Log.w(TAG, "Failed to close server socket", e)
        }
        serverSocket = null

        writer?.shutdownNow()
        writer = null

        try {
            socket?.close()
        } catch (e: IOException) {
            Log.w(TAG, "Failed to close socket", e)
        }
        socket = null
    }

    private fun attach(s: Socket, gen: Int, peerAddress: String) {
        s.tcpNoDelay = true

        synchronized(lock) {
            if (gen != generation) {
                s.close()
                return
            }

            socket = s
            writer = Executors.newSingleThreadExecutor()
            _status.value = _status.value.copy(
                state = LinkState.Linked,
                peerAddress = peerAddress,
                linkedSince = SystemClock.elapsedRealtime(),
            )
        }

        if (!_status.value.isHost) {
            onJoined?.invoke(peerAddress)
        }

        thread(name = "LinkReceive") { receive(s, gen) }
    }

    private fun receive(s: Socket, gen: Int) {
        try {
            val input = DataInputStream(BufferedInputStream(s.getInputStream()))
            val message = ByteArray(2)

            // readFully waits for a whole message, however TCP splits or merges the bytes
            while (true) {
                input.readFully(message)
                bytes.incrementAndGet()
                Emulator.emulator.linkCableData(message[1])
            }
        } catch (e: IOException) {
            // Peer closed the connection, or we closed the socket
        }

        end(gen, LinkState.Lost, "The other player left.")
    }

    // The address the other player enters to join. Prefers Wi-Fi, then the phone's own hotspot.
    fun localAddress(): LocalAddress? {
        val candidates = try {
            NetworkInterface.getNetworkInterfaces()?.toList().orEmpty()
                .filter { it.isUp && !it.isLoopback }
                .flatMap { nic ->
                    nic.inetAddresses.toList()
                        .filterIsInstance<Inet4Address>()
                        .filter { it.isSiteLocalAddress }
                        .map { nic.name to (it.hostAddress ?: "") }
                }
        } catch (e: Exception) {
            Log.w(TAG, "Failed to read network interfaces", e)
            emptyList()
        }

        candidates.firstOrNull { it.first.startsWith("wlan") }?.let {
            return LocalAddress(it.second, "Wi-Fi")
        }

        candidates.firstOrNull { it.first.startsWith("ap") || it.first.startsWith("swlan") }?.let {
            return LocalAddress(it.second, "Hotspot")
        }

        return candidates.firstOrNull()?.let { LocalAddress(it.second, it.first) }
    }
}

// A word or two for the game menu
fun LinkStatus.shortLabel(): String = when (state) {
    LinkState.Hosting -> "Hosting"
    LinkState.Joining -> "Joining"
    LinkState.Linked -> "Linked"
    LinkState.Lost -> "Link lost"
    else -> "Not linked"
}

// One line for the status row in Options
fun LinkStatus.describe(): String = when (state) {
    LinkState.None -> "Not linked"
    LinkState.Hosting -> "Hosting, waiting for a player"
    LinkState.Joining -> "Joining $peerAddress"
    LinkState.Linked -> "Linked with $peerAddress"
    LinkState.Lost -> "Link lost. $message"
    LinkState.Failed -> message
}
