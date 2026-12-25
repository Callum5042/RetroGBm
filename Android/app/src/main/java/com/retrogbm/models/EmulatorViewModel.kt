package com.retrogbm.models

import android.os.SystemClock
import android.util.Log
import androidx.lifecycle.ViewModel
import androidx.lifecycle.viewModelScope
import com.retrogbm.EmulatorWrapper
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.Job
import kotlinx.coroutines.cancelAndJoin
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.isActive
import kotlinx.coroutines.launch
import kotlinx.coroutines.runBlocking
import kotlinx.coroutines.withTimeoutOrNull
import java.util.Date
import java.util.concurrent.TimeUnit

class Emulator {
    companion object {
        init {
            System.loadLibrary("retrogbm")
        }

        var emulator: EmulatorWrapper = EmulatorWrapper()
    }
}

// A game from when it is loaded until the player leaves it
class GameSession(val fileName: String, val checksum: String) {
    val started = Date()

    // Play time that isn't in the profile yet, and when the clock was last started. Null while it is stopped
    private var unsavedMillis = 0L
    private var clockStarted: Long? = SystemClock.elapsedRealtime()

    fun startClock() {
        if (clockStarted == null) {
            clockStarted = SystemClock.elapsedRealtime()
        }
    }

    // Time in the background doesn't count as playing
    fun stopClock() {
        addClockTime()
        clockStarted = null
    }

    // The whole minutes played since the last call. The rest is kept for the next one
    fun takeMinutes(): Int {
        addClockTime()

        val minutes = TimeUnit.MILLISECONDS.toMinutes(unsavedMillis)
        unsavedMillis -= TimeUnit.MINUTES.toMillis(minutes)
        return minutes.toInt()
    }

    private fun addClockTime() {
        val from = clockStarted ?: return
        val now = SystemClock.elapsedRealtime()
        unsavedMillis += now - from
        clockStarted = now
    }
}

class EmulatorViewModel : ViewModel() {

    val emulator get() = Emulator.emulator

    // Kept here so it survives the screen rotating. Null before a game is loaded and after it ends
    var game: GameSession? = null
        private set

    // Why the game stopped by itself. Null while all is well
    val gameError = MutableStateFlow<String?>(null)

    // Kept here so they survive the screen rotating, like the game
    val fastForward = MutableStateFlow(false)
    val rewinding = MutableStateFlow(false)

    private var tickJob: Job? = null

    fun setFastForward(enabled: Boolean, speed: Int) {
        fastForward.value = enabled
        emulator.setSpeed(if (enabled) speed else 1)
    }

    fun setRewinding(enabled: Boolean) {
        rewinding.value = enabled
        emulator.setRewinding(enabled)
    }

    fun startGame(session: GameSession) {
        game = session

        // Background thread which the emulator runs on
        tickJob = viewModelScope.launch(Dispatchers.Default) {
            try {
                while (isActive && Emulator.emulator.isRunning()) {
                    Emulator.emulator.tick()
                }
            } catch (e: RuntimeException) {
                Log.e("EmulatorViewModel", "The game stopped", e)
                gameError.value = e.message ?: "Unknown"
            }
        }
    }

    // The emulator is shared by every screen, so the game must have let go of it before another is loaded.
    // onStopped runs once the emulator thread has finished, while the emulator still holds this game
    fun endGame(onStopped: (GameSession) -> Unit) {
        val session = game ?: return
        game = null

        // A paused emulator checks in every 100 ms
        runBlocking {
            withTimeoutOrNull(1000) { tickJob?.cancelAndJoin() }
        }

        onStopped(session)
        emulator.stop()
    }

    override fun onCleared() {
        super.onCleared()
        tickJob?.cancel()
    }
}