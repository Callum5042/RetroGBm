package com.retrogbm

import java.nio.ByteBuffer

/** A process-lifetime sink shared by both cores, independent of any Activity/surface. */
class DisplayOutput {
    private external fun nativeCreate(): Long
    private external fun nativeCopy(ptr: Long, target: ByteBuffer, dimensions: IntArray)
    private external fun nativeClear(ptr: Long)
    val nativePtr = nativeCreate()

    // Set by the UI thread. When another game opens, the old screen detaches after the new one attaches
    @Volatile private var listener: Runnable? = null
    internal fun attach(next: Runnable) { listener = next; next.run() }
    internal fun detach(old: Runnable) { if (listener === old) listener = null }

    // Called from the emulation thread. Do not run UI or GL work here.
    fun onFrameAvailable() { listener?.run() }

    internal fun copyLatest(target: ByteBuffer, dimensions: IntArray) = nativeCopy(nativePtr, target, dimensions)
    internal fun clear() { nativeClear(nativePtr); onFrameAvailable() }
}
