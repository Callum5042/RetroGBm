package com.retrogbm

class DisplayOutput {
    val nativePtr: Long
    private external fun nativeCreate(): Long

    init {
        nativePtr = nativeCreate()
    }

    // Called by the emulator every frame. The screen is 160x144, or 256x224 with a Super Game Boy border
    fun draw(pixels: IntArray, width: Int, height: Int) {
        onDrawCallback?.invoke(pixels, width, height)
    }

    fun onDraw(callback: (pixels: IntArray, width: Int, height: Int) -> Unit) {
        onDrawCallback = callback
    }

    private var onDrawCallback: ((pixels: IntArray, width: Int, height: Int) -> Unit)? = null
}