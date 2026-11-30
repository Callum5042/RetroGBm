package com.retrogbm

import android.util.Log
import com.retrogbm.models.Emulator
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.asStateFlow
import java.io.BufferedInputStream
import java.io.DataInputStream
import java.io.IOException
import java.net.Inet4Address
import java.net.InetSocketAddress
import java.net.NetworkInterface
import java.net.ServerSocket
import java.net.Socket
import java.util.concurrent.ExecutorService
import java.util.concurrent.Executors
import java.util.concurrent.RejectedExecutionException
import kotlin.concurrent.thread

enum class LinkMode { None, Host, Client }

// Link cable over TCP. Each serial byte is sent as two bytes, 0xFF then the data byte,
// the same framing the Windows build uses, so Android and Windows can link either way round.
class LinkSession {

    companion object {
        const val PORT = 54000
        private const val CONNECT_TIMEOUT_MS = 5000
        private const val TAG = "LinkSession"
    }

    private val _status = MutableStateFlow("Not connected")
    val status = _status.asStateFlow()

    // Whether this device is hosting or connecting, from the moment it starts until the session ends
    private val _mode = MutableStateFlow(LinkMode.None)
    val mode = _mode.asStateFlow()

    private val lock = Any()

    // Bumped whenever a session starts or stops, so threads from an older session can tell
    // they are stale and leave the current state alone
    private var generation = 0

    private var socket: Socket? = null
    private var serverSocket: ServerSocket? = null
    private var writer: ExecutorService? = null

    // Listen for one player to connect, as the Windows host does
    fun host() {
        val gen = begin(LinkMode.Host)
        val address = localIpAddress()
        _status.value = "Starting host"

        thread(name = "LinkHost") {
            val server = try {
                ServerSocket().apply {
                    reuseAddress = true
                    bind(InetSocketAddress(PORT))
                }
            } catch (e: IOException) {
                Log.w(TAG, "Failed to listen on port $PORT", e)
                end(gen, "Could not host on port $PORT")
                return@thread
            }

            synchronized(lock) {
                if (gen != generation) {
                    server.close()
                    return@thread
                }

                serverSocket = server
                _status.value = "Hosting on ${address ?: "this device"}, waiting for a player"
            }

            val peer = try {
                server.accept()
            } catch (e: IOException) {
                // Usually hosting was stopped, which makes this a no-op. Otherwise end the session.
                end(gen, "Hosting stopped")
                return@thread
            }

            // Only one player can link, so stop listening
            synchronized(lock) {
                if (serverSocket === server) serverSocket = null
            }
            server.close()

            attach(peer, gen, "Hosting, connected to ${peer.inetAddress.hostAddress}")
        }
    }

    fun connect(ip: String) {
        val gen = begin(LinkMode.Client)
        _status.value = "Connecting to $ip"

        val s = Socket()
        synchronized(lock) { socket = s }

        thread(name = "LinkConnect") {
            try {
                s.connect(InetSocketAddress(ip, PORT), CONNECT_TIMEOUT_MS)
            } catch (e: Exception) {
                Log.w(TAG, "Failed to connect to $ip", e)
                end(gen, "Failed to connect to $ip")
                return@thread
            }

            attach(s, gen, "Connected to $ip")
        }
    }

    fun disconnect() {
        begin(LinkMode.None)
        _status.value = "Not connected"
    }

    fun sendData(data: Byte) {
        val (s, exec) = synchronized(lock) { socket to writer }
        if (s == null || exec == null) return

        try {
            exec.execute {
                try {
                    s.getOutputStream().write(byteArrayOf(0xFF.toByte(), data))
                } catch (e: IOException) {
                    Log.w(TAG, "Failed to send link data", e)
                }
            }
        } catch (e: RejectedExecutionException) {
            // Session closed while the emulator was sending
        }
    }

    // Close whatever session is open and start a new generation
    private fun begin(mode: LinkMode): Int {
        synchronized(lock) {
            closeLocked()
            _mode.value = mode
            generation++
            return generation
        }
    }

    // Close the session if it is still the current one and show why
    private fun end(gen: Int, message: String) {
        synchronized(lock) {
            if (gen != generation) return
            closeLocked()
            _mode.value = LinkMode.None
            _status.value = message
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

    private fun attach(s: Socket, gen: Int, message: String) {
        s.tcpNoDelay = true

        synchronized(lock) {
            if (gen != generation) {
                s.close()
                return
            }

            socket = s
            writer = Executors.newSingleThreadExecutor()
            _status.value = message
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
                Emulator.emulator.linkCableData(message[1])
            }
        } catch (e: IOException) {
            // Peer closed the connection, or we closed the socket
        }

        end(gen, "Disconnected")
    }

    // The address the other player enters to connect. Prefers Wi-Fi, then the phone's own hotspot.
    fun localIpAddress(): String? {
        val candidates = try {
            NetworkInterface.getNetworkInterfaces()?.toList().orEmpty()
                .filter { it.isUp && !it.isLoopback }
                .flatMap { nic ->
                    nic.inetAddresses.toList()
                        .filterIsInstance<Inet4Address>()
                        .filter { it.isSiteLocalAddress }
                        .map { nic.name to it.hostAddress }
                }
        } catch (e: Exception) {
            Log.w(TAG, "Failed to read network interfaces", e)
            emptyList()
        }

        return candidates.firstOrNull { it.first.startsWith("wlan") }?.second
            ?: candidates.firstOrNull { it.first.startsWith("ap") || it.first.startsWith("swlan") }?.second
            ?: candidates.firstOrNull()?.second
    }
}
