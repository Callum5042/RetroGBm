package com.retrogbm.video

import android.content.res.AssetManager
import android.opengl.GLES20.*
import android.opengl.GLSurfaceView
import com.retrogbm.DisplayOutput
import java.nio.ByteBuffer
import java.nio.ByteOrder
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10
import kotlin.math.min
import kotlin.math.roundToInt

/** One textured triangle. All GL calls and the staging buffer belong to the GL thread. */
internal class FrameRenderer(
    private val frames: DisplayOutput,
    private val assets: AssetManager,
    private val frameSizeChanged: (Int, Int) -> Unit
) : GLSurfaceView.Renderer {
    private var uploaded = 0L
    private var width = 0
    private var height = 0
    private var surfaceWidth = 0
    private var surfaceHeight = 0

    private val staging = ByteBuffer.allocateDirect(256 * 224 * 4).order(ByteOrder.nativeOrder())
    private val vertices = ByteBuffer.allocateDirect(6 * 4).order(ByteOrder.nativeOrder())
        .asFloatBuffer().apply { put(floatArrayOf(-1f, -1f, 3f, -1f, -1f, 3f)); position(0) }
    private val scratch = IntArray(1)

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        // All previous names vanished with their EGL context. The owned mailbox still
        // has the last complete frame even if the game is paused during recreation.
        width = 0; height = 0; uploaded = 0L
        val program = glCreateProgram()
        val vs = compileAsset(GL_VERTEX_SHADER, "video/frame.vert")
        val fs = compileAsset(GL_FRAGMENT_SHADER, "video/frame.frag")
        glAttachShader(program, vs); glAttachShader(program, fs)
        glBindAttribLocation(program, 0, "aPosition")
        glLinkProgram(program)
        glDeleteShader(vs); glDeleteShader(fs)
        glGetProgramiv(program, GL_LINK_STATUS, scratch, 0)
        check(scratch[0] != GL_FALSE) { glGetProgramInfoLog(program) }
        glUseProgram(program)
        glUniform1i(glGetUniformLocation(program, "uFrame"), 0)

        glGenTextures(1, scratch, 0)
        glActiveTexture(GL_TEXTURE0)
        glBindTexture(GL_TEXTURE_2D, scratch[0])
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE)
        glDisable(GL_DITHER)
        glClearColor(0f, 0f, 0f, 1f)

        glGenBuffers(1, scratch, 0)
        glBindBuffer(GL_ARRAY_BUFFER, scratch[0])
        glBufferData(GL_ARRAY_BUFFER, 6 * 4, vertices, GL_STATIC_DRAW)
        glEnableVertexAttribArray(0)
        glVertexAttribPointer(0, 2, GL_FLOAT, false, 0, 0)
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        surfaceWidth = width; surfaceHeight = height
    }

    override fun onDrawFrame(gl: GL10?) {
        glClear(GL_COLOR_BUFFER_BIT)
        val ticket = frames.copyLatest(staging, uploaded)
        if (ticket != 0L) {
            uploaded = ticket
            val w = ((ticket ushr 16) and 0xffff).toInt()
            val h = (ticket and 0xffff).toInt()
            val resized = w != width || h != height
            width = w; height = h
            if (w > 0 && h > 0) {
                if (resized) {
                    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, null)
                    frameSizeChanged(w, h)
                }
                glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, staging)
            }
        }
        if (width == 0 || height == 0 || surfaceWidth == 0 || surfaceHeight == 0) return
        val fit = min(surfaceWidth.toDouble() / width, surfaceHeight.toDouble() / height)
        val w = (width * fit).roundToInt().coerceIn(1, surfaceWidth)
        val h = (height * fit).roundToInt().coerceIn(1, surfaceHeight)
        glViewport((surfaceWidth - w) / 2, (surfaceHeight - h) / 2, w, h)
        glDrawArrays(GL_TRIANGLES, 0, 3)
    }

    private fun compileAsset(type: Int, name: String): Int {
        val shader = glCreateShader(type)
        glShaderSource(shader, assets.open(name).bufferedReader().use { it.readText() })
        glCompileShader(shader)
        glGetShaderiv(shader, GL_COMPILE_STATUS, scratch, 0)
        check(scratch[0] != GL_FALSE) { glGetShaderInfoLog(shader) }
        return shader
    }
}
