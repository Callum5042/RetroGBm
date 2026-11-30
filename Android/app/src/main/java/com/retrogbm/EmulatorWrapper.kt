package com.retrogbm

enum class JoyPadButton(val buttonCode: Int) {
    A(0),
    B(1),
    Start(2),
    Select(3),
    Up(4),
    Down(5),
    Left(6),
    Right(7)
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

    private var emulatorPtr: Long = 0

    init {
        networkOutput.onSendData { data ->
            linkSession.sendData(data)
        }

        linkSession.onJoined = { address ->
            RetroGBmApp.getInstance().recentHosts.add(address)
        }
    }

    fun loadRom(data: ByteArray, path: String, skipBootRom: Boolean, dmgColourisation: Boolean = true, sgbBorder: Boolean = false) {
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

    fun tick() {
        tick(emulatorPtr)
    }

    fun setDmgColourisation(enabled: Boolean) {
        if (emulatorPtr != 0L) setDmgColourisation(emulatorPtr, enabled)
    }

    fun setSgbBorderEnabled(enabled: Boolean) {
        if (emulatorPtr != 0L) setSgbBorderEnabled(emulatorPtr, enabled)
    }

    fun getVideoBuffer(): IntArray {
        return getVideoBuffer(emulatorPtr)
    }

    fun pressButton(button: JoyPadButton, state: Boolean) {
        pressButton(emulatorPtr, button.buttonCode, state)
    }

    fun setEmulationSpeed(speedMultiplier: Float) {
        setEmulationSpeedMultiplier(emulatorPtr, speedMultiplier)
    }

    // While rewinding, emulation goes back through the last few seconds
    fun setRewinding(rewinding: Boolean) {
        setRewinding(emulatorPtr, rewinding)
    }

    fun getCartridgeTitle(): String {
        return cartridgeGetTitle(emulatorPtr)
    }

    fun stop() {
        stop(emulatorPtr)
    }

    fun isRunning(): Boolean {
        return isRunning(emulatorPtr)
    }

    fun saveState(path: String) {
        saveState(emulatorPtr, path)
    }

    fun loadState(path: String) {
        loadState(emulatorPtr, path)
    }

    fun pause() {
        pause(emulatorPtr)
    }

    fun resume() {
        resume(emulatorPtr)
    }

    fun restart() {
        restart(emulatorPtr)
    }

    fun getCheatCodes(): Array<CheatCode> {
        return getCheatCodes(emulatorPtr)
    }

    fun setCheatCodes(codes: Array<CheatCode>) {
        setCheatCodes(emulatorPtr, codes)
    }

    fun linkCableData(data: Byte) {
        // A link session can be started from Options before a game is loaded
        if (emulatorPtr != 0L) linkCableData(emulatorPtr, data)
    }

    private external fun createEmulator(displayOutputPtr: Long, soundOutputPtr: Long, networkOutputPtr: Long): Long
    private external fun loadRom(emulatorPtr: Long, path: String)
    private external fun loadRomFromByteArray(emulatorPtr: Long, data: ByteArray)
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
}
