package com.retrogbm.video

import android.opengl.GLES20.*
import android.opengl.GLSurfaceView
import com.retrogbm.DisplayOutput
import java.nio.ByteBuffer
import java.nio.ByteOrder
import javax.microedition.khronos.egl.EGLConfig
import javax.microedition.khronos.opengles.GL10

/**
 * The surface is sized by Compose, so a game pixel rarely covers a whole number of screen pixels.
 * The shader keeps game pixels sharp, and blends only the screen pixels that straddle two of them,
 * so they all look the same size. Linear filtering blends across the whole game pixel instead.
 */
internal class FrameRenderer(
    private val display: DisplayOutput,
    private val frameSizeChanged: (Int, Int) -> Unit
) : GLSurfaceView.Renderer {
    // Set by the UI thread
    @Volatile var linearFiltering = false

    private val pixels = ByteBuffer.allocateDirect(256 * 224 * 4)
    private val size = IntArray(2)
    private var textureWidth = 0
    private var textureHeight = 0
    private var frameSizeUniform = 0
    private var blendScaleUniform = 0
    private var surfaceWidth = 0
    private var surfaceHeight = 0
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
            varying vec2 uv;
            void main() {
                gl_Position = vec4(position, 0.0, 1.0);
                uv = vec2(1.0 + position.x, 1.0 - position.y) * 0.5;
            }
        """)
        attach(GL_FRAGMENT_SHADER, """
            // mediump can't place the edge of a game pixel to within a screen pixel
            #ifdef GL_FRAGMENT_PRECISION_HIGH
            precision highp float;
            #else
            precision mediump float;
            #endif
            uniform sampler2D frame;
            uniform vec2 frameSize;
            uniform vec2 blendScale;
            varying vec2 uv;
            void main() {
                vec2 pixel = uv * frameSize;
                vec2 edge = floor(pixel + 0.5);
                vec2 blend = clamp((pixel - edge) * blendScale, -0.5, 0.5);
                gl_FragColor = texture2D(frame, (edge + blend) / frameSize);
            }
        """)
        glLinkProgram(program)
        val result = IntArray(1)
        glGetProgramiv(program, GL_LINK_STATUS, result, 0)
        check(result[0] == GL_TRUE) { glGetProgramInfoLog(program) }
        glUseProgram(program)
        frameSizeUniform = glGetUniformLocation(program, "frameSize")
        blendScaleUniform = glGetUniformLocation(program, "blendScale")
        val position = glGetAttribLocation(program, "position")
        glEnableVertexAttribArray(position)
        glVertexAttribPointer(position, 2, GL_FLOAT, false, 0, vertices)

        glGenTextures(1, result, 0)
        glBindTexture(GL_TEXTURE_2D, result[0])
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE)
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE)
        glDisable(GL_DITHER)
        glClearColor(0f, 0f, 0f, 1f)
    }

    override fun onSurfaceChanged(gl: GL10?, width: Int, height: Int) {
        glViewport(0, 0, width, height)
        surfaceWidth = width
        surfaceHeight = height
    }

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
            glUniform2f(frameSizeUniform, width.toFloat(), height.toFloat())
            frameSizeChanged(width, height)
        } else {
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels)
        }
        // At a scale of 1 this is plain linear filtering
        if (linearFiltering) glUniform2f(blendScaleUniform, 1f, 1f)
        else glUniform2f(blendScaleUniform, surfaceWidth.toFloat() / width, surfaceHeight.toFloat() / height)
        glDrawArrays(GL_TRIANGLES, 0, 3)
    }
}
