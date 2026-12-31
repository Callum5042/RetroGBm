package com.retrogbm

import androidx.annotation.Keep
import java.nio.ByteBuffer
import java.util.concurrent.atomic.AtomicReference

/** A process-lifetime sink shared by both cores, independent of any Activity/surface. */
class DisplayOutput {
    private external fun nativeCreate(): Long
    private external fun nativeCopy(ptr: Long, target: ByteBuffer, dimensions: IntArray)
    private external fun nativeClear(ptr: Long)
    val nativePtr = nativeCreate()

    private val listener = AtomicReference<Runnable?>()
    internal fun attach(next: Runnable) { listener.set(next); next.run() }
    internal fun detach(old: Runnable) { listener.compareAndSet(old, null) }

    // Called from the emulation thread. Do not run UI or GL work here.
    @Keep private fun onFrameAvailable() { listener.get()?.run() }

    internal fun copyLatest(target: ByteBuffer, dimensions: IntArray) = nativeCopy(nativePtr, target, dimensions)
    internal fun clear() { nativeClear(nativePtr); onFrameAvailable() }
}
