package com.audioreciver.phone_receiver

import android.app.Notification
import android.app.NotificationChannel
import android.app.NotificationManager
import android.app.PendingIntent
import android.app.Service
import android.content.Context
import android.content.Intent
import android.content.pm.ServiceInfo
import android.net.wifi.WifiManager
import android.os.Build
import android.os.IBinder
import android.os.PowerManager

/**
 * Foreground service that owns the [AudioReceiver]. Running the UDP -> AudioTrack
 * loop inside a foreground service of type mediaPlayback (plus a Wi-Fi lock and a
 * partial CPU wake lock) is what lets playback survive the screen locking or the
 * app being swiped out of recents. The Activity no longer owns the receiver; it
 * just sends start/stop intents and reads stats back through the companion object.
 */
class AudioService : Service() {

    private val receiver = AudioReceiver()
    private var wifiLock: WifiManager.WifiLock? = null
    private var wakeLock: PowerManager.WakeLock? = null

    override fun onBind(intent: Intent?): IBinder? = null

    override fun onStartCommand(intent: Intent?, flags: Int, startId: Int): Int {
        when (intent?.action) {
            ACTION_STOP -> {
                stopListening()
                return START_NOT_STICKY
            }
            else -> {
                val port = intent?.getIntExtra(EXTRA_PORT, DEFAULT_PORT) ?: DEFAULT_PORT
                startListening(port)
            }
        }
        // Redeliver the original start intent (with its port) if the OS restarts us.
        return START_REDELIVER_INTENT
    }

    private fun startListening(port: Int) {
        if (receiver.isRunning()) return

        lastError = null
        instance = this

        createChannelIfNeeded()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
            startForeground(
                NOTIF_ID,
                buildNotification("Listening on port $port"),
                ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PLAYBACK
            )
        } else {
            startForeground(NOTIF_ID, buildNotification("Listening on port $port"))
        }

        acquireLocks()

        try {
            if (!receiver.start(port)) {
                lastError = "Receiver already running"
                shutdown()
            }
        } catch (e: Exception) {
            lastError = e.message ?: "Could not start listener on port $port"
            shutdown()
        }
    }

    private fun stopListening() {
        lastError = null
        shutdown()
    }

    /** Tear down the receiver, release locks, drop out of the foreground, and stop. */
    private fun shutdown() {
        try { receiver.stop() } catch (_: Exception) {}
        releaseLocks()
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.N) {
            stopForeground(STOP_FOREGROUND_REMOVE)
        } else {
            @Suppress("DEPRECATION")
            stopForeground(true)
        }
        stopSelf()
        if (instance === this) instance = null
    }

    override fun onDestroy() {
        try { receiver.stop() } catch (_: Exception) {}
        releaseLocks()
        if (instance === this) instance = null
        super.onDestroy()
    }

    private fun acquireLocks() {
        val wifi = applicationContext.getSystemService(Context.WIFI_SERVICE) as? WifiManager
        if (wifi != null && wifiLock == null) {
            val mode = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.Q) {
                WifiManager.WIFI_MODE_FULL_LOW_LATENCY
            } else {
                @Suppress("DEPRECATION")
                WifiManager.WIFI_MODE_FULL_HIGH_PERF
            }
            wifiLock = wifi.createWifiLock(mode, "audio-reciver:wifi").apply {
                setReferenceCounted(false)
                acquire()
            }
        }

        val power = applicationContext.getSystemService(Context.POWER_SERVICE) as? PowerManager
        if (power != null && wakeLock == null) {
            wakeLock = power.newWakeLock(
                PowerManager.PARTIAL_WAKE_LOCK,
                "audio-reciver:cpu"
            ).apply {
                setReferenceCounted(false)
                acquire()
            }
        }
    }

    private fun releaseLocks() {
        try { if (wifiLock?.isHeld == true) wifiLock?.release() } catch (_: Exception) {}
        try { if (wakeLock?.isHeld == true) wakeLock?.release() } catch (_: Exception) {}
        wifiLock = null
        wakeLock = null
    }

    private fun createChannelIfNeeded() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            val mgr = getSystemService(NotificationManager::class.java)
            if (mgr.getNotificationChannel(CHANNEL_ID) == null) {
                val channel = NotificationChannel(
                    CHANNEL_ID,
                    "Audio playback",
                    NotificationManager.IMPORTANCE_LOW
                ).apply {
                    description = "Keeps the audio stream alive in the background"
                    setShowBadge(false)
                    setSound(null, null)
                }
                mgr.createNotificationChannel(channel)
            }
        }
    }

    private fun buildNotification(text: String): Notification {
        val openPi = PendingIntent.getActivity(
            this,
            0,
            Intent(this, MainActivity::class.java)
                .setFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP),
            pendingIntentFlags()
        )
        val stopPi = PendingIntent.getService(
            this,
            1,
            Intent(this, AudioService::class.java).setAction(ACTION_STOP),
            pendingIntentFlags()
        )

        val builder = if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
            Notification.Builder(this, CHANNEL_ID)
        } else {
            @Suppress("DEPRECATION")
            Notification.Builder(this)
        }

        builder
            .setContentTitle("Audio Receiver")
            .setContentText(text)
            .setSmallIcon(android.R.drawable.ic_media_play)
            .setContentIntent(openPi)
            .setOngoing(true)
            .setOnlyAlertOnce(true)

        @Suppress("DEPRECATION")
        builder.addAction(android.R.drawable.ic_menu_close_clear_cancel, "Stop", stopPi)

        return builder.build()
    }

    private fun pendingIntentFlags(): Int =
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.M) {
            PendingIntent.FLAG_UPDATE_CURRENT or PendingIntent.FLAG_IMMUTABLE
        } else {
            PendingIntent.FLAG_UPDATE_CURRENT
        }

    companion object {
        const val ACTION_STOP = "com.audioreciver.phone_receiver.action.STOP"
        const val EXTRA_PORT = "port"
        private const val DEFAULT_PORT = 5005
        private const val CHANNEL_ID = "audio_receiver_playback"
        private const val NOTIF_ID = 42

        @Volatile private var instance: AudioService? = null
        @Volatile private var lastError: String? = null

        fun isRunning(): Boolean = instance?.receiver?.isRunning() == true

        /** Receiver stats for the UI, plus the last start error (null when clean). */
        fun stats(): Map<String, Any?> {
            val base = instance?.receiver?.stats() ?: mapOf(
                "running" to false,
                "packetsReceived" to 0L,
                "packetsDropped" to 0L,
                "bytesReceived" to 0L,
                "lastSenderHost" to null,
                "lastPacketAgeMs" to -1L
            )
            return base + mapOf("error" to lastError)
        }
    }
}
