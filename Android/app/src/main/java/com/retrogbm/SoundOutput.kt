package com.retrogbm

import android.media.AudioFormat
import android.media.AudioManager
import android.media.AudioTrack
import android.util.Log
import kotlin.math.sin

class SoundOutput {
    val nativePtr: Long
    private external fun nativeCreate(): Long

    init {
        nativePtr = nativeCreate()
    }

    private val sampleRate = 22050
    private val bufferSize = 1024

    fun start() {
        audioTrack.play()
    }

    fun stop() {
        audioTrack.stop()
    }

    fun playBufferedSamples(samples: ByteArray) {
        if (!this.audioOn) {
            return
        }

        // At normal speed the game waits for the sound, which keeps them together. While fast-forwarding
        // it must not wait, so what doesn't fit is dropped
        val mode = if (fastForward) AudioTrack.WRITE_NON_BLOCKING else AudioTrack.WRITE_BLOCKING
        audioTrack.write(samples, 0, samples.size, mode)
    }

    fun toggleAudio(audioOn: Boolean) {
        this.audioOn = audioOn
    }

    // Plays the sound faster too, so it is higher rather than broken up. The phone limits how fast that can be
    fun setSpeed(speed: Int) {
        fastForward = speed > 1

        val fastest = 2 * AudioTrack.getNativeOutputSampleRate(AudioManager.STREAM_MUSIC)
        audioTrack.playbackRate = (sampleRate * speed).coerceAtMost(fastest)
    }

    @Volatile
    private var fastForward = false

    private var audioOn = true;

    private val audioTrack = AudioTrack(
        AudioManager.STREAM_MUSIC,
        sampleRate,
        AudioFormat.CHANNEL_OUT_STEREO,
        AudioFormat.ENCODING_PCM_8BIT,
        bufferSize,
        AudioTrack.MODE_STREAM
    )
}
