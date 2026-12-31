package com.retrogbm.video

import android.opengl.GLES20.*
import android.opengl.GLSurfaceView
import com.retrogbm.DisplayOutput
import java.nio.ByteBuffer
import java.nio.ByteOrder
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/** The surface is sized by Compose. Present the latest frame with one nearest-sampled texture. */
internal class FrameRenderer(
    private val display: DisplayOutput,
    private val frameSizeChanged: (Int, Int) -> Unit
) : GLSurfaceView.Renderer {
    private val pixels = ByteBuffer.allocateDirect(256 * 224 * 4)
    private val size = IntArray(2)
    private var textureWidth = 0
    private var textureHeight = 0
    private val vertices = ByteBuffer.allocateDirect(6 * 4).order(ByteOrder.nativeOrder())
        .asFloatBuffer().apply { put(floatArrayOf(-1f, -1f, 3f, -1f, -1f, 3f)); rewind() }

    override fun onSurfaceCreated(gl: GL10?, config: EGLConfig?) {
        textureWidth = 0
        textureHeight = 0
        val program = glCreateProgram()
        fun attach(type: Int, source: String) {
            val shader = glCreateShader(type)
            glShaderSource(shader, source)
            glCompileShader(shader)
            glAttachShader(program, shader)
            glDeleteShader(shader)
        }
        attach(GL_VERTEX_SHADER, """
            attribute vec2 position;
            varying mediump vec2 uv;
            void main() {
                gl_Position = vec4(position, 0.0, 1.0);
                uv = vec2(1.0 + position.x, 1.0 - position.y) * 0.5;
            }
        """)
        attach(GL_FRAGMENT_SHADER, """
            precision mediump float;
            uniform sampler2D frame;
            varying mediump vec2 uv;
            void main() { gl_FragColor = texture2D(frame, uv); }
        """)
        glLinkProgram(program)
        val result = IntArray(1)
        glGetProgramiv(program, GL_LINK_STATUS, result, 0)
        check(result[0] == GL_TRUE) { glGetProgramInfoLog(program) }
        glUseProgram(program)
        val position = glGetAttribLocation(program, "position")
        glEnableVertexAttribArray(position)
        glVertexAttribPointer(position, 2, GL_FLOAT, false, 0, vertices)

        glGenTextures(1, result, 0)
        glBindTexture(GL_TEXTURE_2D, result[0])
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE)
        glDisable(GL_DITHER)
        glClearColor(0f, 0f, 0f, 1f)
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) = glViewport(0, 0, width, height)

    override fun onDrawFrame(gl: GL10?) {
        display.copyLatest(pixels, size)
        val (width, height) = size
        if (width == 0) {
            glClear(GL_COLOR_BUFFER_BIT)
            return
        }
        if (width != textureWidth || height != textureHeight) {
            glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels)
            textureWidth = width
            textureHeight = height
            frameSizeChanged(width, height)
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels)
        }
        glDrawArrays(GL_TRIANGLES, 0, 3)
    }
}
