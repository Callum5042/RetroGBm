package com.retrogbm.video

import android.app.ActivityManager
import android.content.Context
import android.opengl.GLSurfaceView
import androidx.lifecycle.DefaultLifecycleObserver
import androidx.lifecycle.LifecycleOwner
import com.retrogbm.DisplayOutput

/** The surface is a child of the existing Compose layout, not a separate activity. */
internal class GameScreenView(
    context: Context,
    private val frames: DisplayOutput,
    private val owner: LifecycleOwner,
    onFrameSize: (Int, Int) -> Unit
) : GLSurfaceView(context), DefaultLifecycleObserver {
    private val signal = Runnable { requestRender() }

    init {
        val manager = context.getSystemService(Context.ACTIVITY_SERVICE) as ActivityManager
        // The fixed shaders also work on ES 2, so we don't exclude older devices.
        val major = if (manager.deviceConfigurationInfo.reqGlEsVersion >= 0x30000) 3 else 2
        setEGLContextClientVersion(major)
        setEGLConfigChooser(8, 8, 8, 0, 0, 0)
        setRenderer(FrameRenderer(frames, context.assets) { w, h -> post { onFrameSize(w, h) } })
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        owner.lifecycle.addObserver(this)
    }

    override fun onResume(owner: LifecycleOwner) {
        super<GLSurfaceView>.onResume()
        frames.attach(signal)
    }

    override fun onPause(owner: LifecycleOwner) {
        frames.detach(signal)
        super<GLSurfaceView>.onPause()
    }

    override fun onDetachedFromWindow() {
        frames.detach(signal)
        owner.lifecycle.removeObserver(this)
        super.onDetachedFromWindow()
    }
}
