package com.retrogbm.video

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
    private val renderer = FrameRenderer(frames) { w, h -> post { onFrameSize(w, h) } }

    init {
        setEGLContextClientVersion(2)
        setEGLConfigChooser(8, 8, 8, 0, 0, 0)
        setRenderer(renderer)
        renderMode = RENDERMODE_WHEN_DIRTY
    }

    override fun onAttachedToWindow() {
        super.onAttachedToWindow()
        owner.lifecycle.addObserver(this)
    }

    override fun onResume(owner: LifecycleOwner) {
        // It may have been changed in the settings
        renderer.linearFiltering = context.getSharedPreferences("retrogbm_settings_prefs", Context.MODE_PRIVATE)
            .getBoolean("linear_filtering", false)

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
