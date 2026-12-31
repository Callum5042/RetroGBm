package com.retrogbm

import android.os.Handler
import android.os.Looper
import android.widget.Toast
import java.util.concurrent.atomic.AtomicBoolean

enum class JoyPadButton(val buttonCode: Int) {
    A(0),
    B(1),
    Start(2),
    Select(3),
    Up(4),
    Down(5),
    Left(6),
    Right(7),
    // GBA only
    L(8),
    R(9)
}

data class CheatCode(
    var name: String,
    var code: Array<String>,
    var enabled: Boolean
)

class EmulatorWrapper {

    val displayOutput: DisplayOutput = DisplayOutput()
    val soundOutput: SoundOutput = SoundOutput()
    val networkOutput: NetworkOutput = NetworkOutput()

    val linkSession: LinkSession = LinkSession()

    // One of these is set, by the core the loaded game runs on
    private var emulatorPtr: Long = 0
    private var gbaPtr: Long = 0

    // Native writes retry while dirty. Report one warning per outage, including a final
    // flush while pausing or exiting. The emulation thread has no Android Looper.
    private val batteryFailureReported = AtomicBoolean(false)

    private fun reportBatteryFailure(failed: Boolean) {
        if (batteryFailureReported.getAndSet(failed) == failed || !failed) return
        Handler(Looper.getMainLooper()).post {
            Toast.makeText(RetroGBmApp.getInstance(), "Could not write the game's battery save. Check free space; any previous save is unchanged.", Toast.LENGTH_LONG).show()
        }
    }

    val isGba: Boolean get() = gbaPtr != 0L

    init {
        networkOutput.onSendData { data ->
            linkSession.sendData(data)
        }

        linkSession.onJoined = { address ->
            RetroGBmApp.getInstance().recentHosts.add(address)
        }
    }

    fun loadRom(data: ByteArray, path: String, skipBootRom: Boolean, dmgColourisation: Boolean = true, sgbBorder: Boolean = false) {
        // The sound output is shared, and the last game may have been fast-forwarding
        soundOutput.setSpeed(1)

        gbaPtr = 0
        emulatorPtr = createEmulator(
            displayOutput.nativePtr,
            soundOutput.nativePtr,
            networkOutput.nativePtr
        )

        setBatteryPath(emulatorPtr, path)
        setBootRom(emulatorPtr, !skipBootRom)
        setDmgColourisation(emulatorPtr, dmgColourisation)
        setSgbBorderEnabled(emulatorPtr, sgbBorder)
        loadRomFromByteArray(emulatorPtr, data)
    }

    // Loads a GBA game, and its save from savePath if the file is there.
    // False when the file isn't a GBA ROM.
    fun loadGbaRom(data: ByteArray, savePath: String): Boolean {
        emulatorPtr = 0
        batteryFailureReported.set(false)
        gbaPtr = gbaCreate(displayOutput.nativePtr)
        return gbaLoadRom(gbaPtr, data, savePath)
    }

    // Why a Game Boy ROM can't be played, or null when it can be
    fun getGameBoyRomError(data: ByteArray): String? {
        return gameBoyRomError(data).ifEmpty { null }
    }

    // Throws a RuntimeException if the game can't carry on
    fun tick() {
        if (isGba) reportBatteryFailure(gbaTick(gbaPtr)) else tick(emulatorPtr)
    }

    fun setDmgColourisation(enabled: Boolean) {
        if (emulatorPtr != 0L) setDmgColourisation(emulatorPtr, enabled)
    }

    fun setSgbBorderEnabled(enabled: Boolean) {
        if (emulatorPtr != 0L) setSgbBorderEnabled(emulatorPtr, enabled)
    }

    // Enable Sound, for whichever core runs the game
    fun setAudioEnabled(enabled: Boolean) {
        soundOutput.toggleAudio(enabled)
        if (isGba) gbaSetAudioEnabled(gbaPtr, enabled)
    }

    fun getVideoBuffer(): IntArray {
        return if (isGba) gbaGetVideoBuffer(gbaPtr) else getVideoBuffer(emulatorPtr)
    }

    fun pressButton(button: JoyPadButton, state: Boolean) {
        if (isGba) {
            gbaPressButton(gbaPtr, button.buttonCode, state)
        } else if (button != JoyPadButton.L && button != JoyPadButton.R) {
            pressButton(emulatorPtr, button.buttonCode, state)
        }
    }

    // How many times faster than normal the game runs. The cores take the time a frame lasts
    fun setSpeed(speed: Int) {
        val frameTime = 1.0f / speed
        if (isGba) {
            gbaSetFrameTimeMultiplier(gbaPtr, frameTime)
        } else {
            soundOutput.setSpeed(speed)
            setEmulationSpeedMultiplier(emulatorPtr, frameTime)
        }
    }

    // While rewinding, emulation goes back through the last few seconds.
    fun setRewinding(rewinding: Boolean) {
        if (isGba) gbaSetRewinding(gbaPtr, rewinding) else setRewinding(emulatorPtr, rewinding)
    }

    fun getCartridgeTitle(): String {
        return if (isGba) gbaGetTitle(gbaPtr) else cartridgeGetTitle(emulatorPtr)
    }

    fun stop() {
        if (isGba) reportBatteryFailure(gbaStop(gbaPtr)) else stop(emulatorPtr)
    }

    fun isRunning(): Boolean {
        return if (isGba) gbaIsRunning(gbaPtr) else isRunning(emulatorPtr)
    }

    // Throws a RuntimeException, with a message for the player, if the state
    // can't be written or loaded
    fun saveState(path: String) {
        if (isGba) gbaSaveState(gbaPtr, path) else saveState(emulatorPtr, path)
    }

    fun loadState(path: String) {
        if (isGba) gbaLoadState(gbaPtr, path) else loadState(emulatorPtr, path)
    }

    fun pause() {
        if (isGba) reportBatteryFailure(gbaPause(gbaPtr, true)) else pause(emulatorPtr)
    }

    fun resume() {
        if (isGba) reportBatteryFailure(gbaPause(gbaPtr, false)) else resume(emulatorPtr)
    }

    fun restart() {
        if (isGba) gbaRestart(gbaPtr) else restart(emulatorPtr)
    }

    fun getCheatCodes(): Array<CheatCode> {
        return if (isGba) gbaGetCheatCodes(gbaPtr) else getCheatCodes(emulatorPtr)
    }

    fun setCheatCodes(codes: Array<CheatCode>) {
        if (isGba) gbaSetCheatCodes(gbaPtr, codes) else setCheatCodes(emulatorPtr, codes)
    }

    // GBA only: why the codes, one per line, can't be used, or null when they
    // can. index is where the cheat sits in the list, or the list's size for a
    // new one, as the cheats before it can change how its codes decode.
    fun validateCheatCodes(code: String, index: Int): String? {
        if (!isGba) return null
        return gbaValidateCheatCodes(gbaPtr, code, index).ifEmpty { null }
    }

    fun linkCableData(data: Byte) {
        // A link session can be started from Options before a game is loaded
        if (emulatorPtr != 0L) linkCableData(emulatorPtr, data)
    }

    private external fun createEmulator(displayOutputPtr: Long, soundOutputPtr: Long, networkOutputPtr: Long): Long
    private external fun loadRom(emulatorPtr: Long, path: String)
    private external fun loadRomFromByteArray(emulatorPtr: Long, data: ByteArray)
    private external fun gameBoyRomError(data: ByteArray): String
    private external fun tick(emulatorPtr: Long)
    private external fun stop(emulatorPtr: Long)
    private external fun isRunning(emulatorPtr: Long): Boolean

    private external fun getVideoBuffer(emulatorPtr: Long): IntArray
    private external fun pressButton(emulatorPtr: Long, button: Int, state: Boolean)

    private external fun cartridgeGetTitle(emulatorPtr: Long): String

    private external fun saveState(emulatorPtr: Long, path: String)
    private external fun loadState(emulatorPtr: Long, path: String)

    private external fun setBatteryPath(emulatorPtr: Long, path: String)

    private external fun pause(emulatorPtr: Long)
    private external fun resume(emulatorPtr: Long)
    private external fun restart(emulatorPtr: Long)
    private external fun setEmulationSpeedMultiplier(emulatorPtr: Long, speedMultiplier: Float)
    private external fun setRewinding(emulatorPtr: Long, rewinding: Boolean)

    private external fun getCheatCodes(emulatorPtr: Long): Array<CheatCode>
    private external fun setCheatCodes(emulatorPtr: Long, codes: Array<CheatCode>)

    private external fun setBootRom(emulatorPtr: Long, enabled: Boolean)
    private external fun setDmgColourisation(emulatorPtr: Long, enabled: Boolean)
    private external fun setSgbBorderEnabled(emulatorPtr: Long, enabled: Boolean)

    private external fun linkCableData(emulatorPtr: Long, data: Byte)

    private external fun gbaCreate(displayOutputPtr: Long): Long
    private external fun gbaLoadRom(gbaPtr: Long, data: ByteArray, savePath: String): Boolean
    private external fun gbaTick(gbaPtr: Long): Boolean
    private external fun gbaStop(gbaPtr: Long): Boolean
    private external fun gbaIsRunning(gbaPtr: Long): Boolean
    private external fun gbaPause(gbaPtr: Long, paused: Boolean): Boolean
    private external fun gbaRestart(gbaPtr: Long)
    private external fun gbaSetRewinding(gbaPtr: Long, rewinding: Boolean)
    private external fun gbaSaveState(gbaPtr: Long, path: String)
    private external fun gbaGetCheatCodes(gbaPtr: Long): Array<CheatCode>
    private external fun gbaSetCheatCodes(gbaPtr: Long, codes: Array<CheatCode>)
    private external fun gbaValidateCheatCodes(gbaPtr: Long, code: String, index: Int): String
    private external fun gbaLoadState(gbaPtr: Long, path: String)
    private external fun gbaSetAudioEnabled(gbaPtr: Long, enabled: Boolean)
    private external fun gbaPressButton(gbaPtr: Long, button: Int, pressed: Boolean)
    private external fun gbaSetFrameTimeMultiplier(gbaPtr: Long, multiplier: Float)
    private external fun gbaGetTitle(gbaPtr: Long): String
    private external fun gbaGetVideoBuffer(gbaPtr: Long): IntArray
}
