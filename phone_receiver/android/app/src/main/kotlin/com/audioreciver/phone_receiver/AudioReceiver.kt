package com.audioreciver.phone_receiver

import android.media.AudioAttributes
import android.media.AudioFormat
import android.media.AudioTrack
import android.os.Build
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.util.concurrent.atomic.AtomicBoolean
import java.util.concurrent.atomic.AtomicLong
import kotlin.math.max

class AudioReceiver {

    private var socket: DatagramSocket? = null
    private var track: AudioTrack? = null
    private var thread: Thread? = null
    private val running = AtomicBoolean(false)

    private val packetsReceived = AtomicLong(0)
    private val packetsDropped = AtomicLong(0)
    private val bytesReceived = AtomicLong(0)
    private var lastSeq: Long = -1L
    private var lastSenderHost: String? = null
    @Volatile private var lastPacketAtMs: Long = 0L

    fun isRunning(): Boolean = running.get()

    @Synchronized
    fun start(port: Int): Boolean {
        if (running.get()) return false

        resetStats()

        socket = DatagramSocket(port).also {
            it.receiveBufferSize = 512 * 1024
            it.soTimeout = 1000
        }

        val bufMin = AudioTrack.getMinBufferSize(
            SAMPLE_RATE,
            AudioFormat.CHANNEL_OUT_STEREO,
            AudioFormat.ENCODING_PCM_16BIT
        )
        val targetBuf = SAMPLE_RATE * 4 * TARGET_BUFFER_MS / 1000
        val bufSize = max(bufMin, targetBuf)

        val builder = AudioTrack.Builder()
            .setAudioAttributes(
                AudioAttributes.Builder()
                    .setUsage(AudioAttributes.USAGE_MEDIA)
                    .setContentType(AudioAttributes.CONTENT_TYPE_MUSIC)
                    .build()
            )
            .setAudioFormat(
                AudioFormat.Builder()
                    .setSampleRate(SAMPLE_RATE)
                    .setChannelMask(AudioFormat.CHANNEL_OUT_STEREO)
                    .setEncoding(AudioFormat.ENCODING_PCM_16BIT)
                    .build()
            )
            .setBufferSizeInBytes(bufSize)
            .setTransferMode(AudioTrack.MODE_STREAM)

        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            builder.setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY)
        }

        track = builder.build().also { it.play() }

        running.set(true)
        thread = Thread({ receiveLoop() }, "audio-receiver-rx").apply {
            priority = Thread.MAX_PRIORITY
            start()
        }
        return true
    }

    @Synchronized
    fun stop() {
        running.set(false)
        try { socket?.close() } catch (_: Exception) {}
        try { thread?.join(1000) } catch (_: Exception) {}
        try { track?.pause(); track?.flush(); track?.stop() } catch (_: Exception) {}
        try { track?.release() } catch (_: Exception) {}
        socket = null
        track = null
        thread = null
    }

    fun stats(): Map<String, Any?> = mapOf(
        "running" to running.get(),
        "packetsReceived" to packetsReceived.get(),
        "packetsDropped" to packetsDropped.get(),
        "bytesReceived" to bytesReceived.get(),
        "lastSenderHost" to lastSenderHost,
        "lastPacketAgeMs" to if (lastPacketAtMs == 0L) -1L
            else (System.currentTimeMillis() - lastPacketAtMs)
    )

    private fun resetStats() {
        packetsReceived.set(0)
        packetsDropped.set(0)
        bytesReceived.set(0)
        lastSeq = -1L
        lastSenderHost = null
        lastPacketAtMs = 0L
    }

    private fun receiveLoop() {
        val buf = ByteArray(2048)
        val pkt = DatagramPacket(buf, buf.size)
        val sock = socket ?: return
        val trk = track ?: return

        while (running.get()) {
            try {
                sock.receive(pkt)
            } catch (_: java.net.SocketTimeoutException) {
                continue
            } catch (_: Exception) {
                if (!running.get()) break else continue
            }

            val len = pkt.length
            if (len < HEADER_SIZE) continue

            if (buf[0] != 0x41.toByte() || buf[1] != 0x52.toByte() ||
                buf[2] != 0x43.toByte() || buf[3] != 0x56.toByte()) continue

            val seq = ((buf[4].toInt() and 0xFF)) or
                    ((buf[5].toInt() and 0xFF) shl 8) or
                    ((buf[6].toInt() and 0xFF) shl 16) or
                    ((buf[7].toInt() and 0xFF) shl 24)
            val seqU = seq.toLong() and 0xFFFFFFFFL

            if (lastSeq >= 0) {
                val expected = (lastSeq + 1) and 0xFFFFFFFFL
                if (seqU != expected) {
                    val gap = ((seqU - expected) and 0xFFFFFFFFL)
                    if (gap in 1..10_000) packetsDropped.addAndGet(gap)
                }
            }
            lastSeq = seqU

            val payloadLen = len - HEADER_SIZE
            if (payloadLen <= 0) continue

            try {
                trk.write(buf, HEADER_SIZE, payloadLen)
            } catch (_: Exception) { /* swallow; will surface via stats */ }

            packetsReceived.incrementAndGet()
            bytesReceived.addAndGet(payloadLen.toLong())
            lastSenderHost = pkt.address?.hostAddress
            lastPacketAtMs = System.currentTimeMillis()
        }
    }

    companion object {
        private const val SAMPLE_RATE = 48_000
        private const val HEADER_SIZE = 12
        private const val TARGET_BUFFER_MS = 60
    }
}
