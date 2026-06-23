package com.audioreciver.phone_receiver

import android.Manifest
import android.content.Intent
import android.content.pm.PackageManager
import android.os.Build
import io.flutter.embedding.android.FlutterActivity
import io.flutter.embedding.engine.FlutterEngine
import io.flutter.plugin.common.MethodChannel

class MainActivity : FlutterActivity() {

    private lateinit var channel: MethodChannel

    override fun configureFlutterEngine(flutterEngine: FlutterEngine) {
        super.configureFlutterEngine(flutterEngine)
        channel = MethodChannel(flutterEngine.dartExecutor.binaryMessenger, CHANNEL)
        channel.setMethodCallHandler { call, result ->
            when (call.method) {
                "start" -> {
                    if (AudioService.isRunning()) {
                        result.success(false)
                    } else {
                        try {
                            val port = call.argument<Int>("port") ?: 5005
                            val intent = Intent(this, AudioService::class.java)
                                .putExtra(AudioService.EXTRA_PORT, port)
                            if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.O) {
                                startForegroundService(intent)
                            } else {
                                startService(intent)
                            }
                            result.success(true)
                        } catch (e: Exception) {
                            result.error("START_FAILED", e.message, null)
                        }
                    }
                }
                "stop" -> {
                    try {
                        startService(
                            Intent(this, AudioService::class.java)
                                .setAction(AudioService.ACTION_STOP)
                        )
                        result.success(true)
                    } catch (e: Exception) {
                        result.error("STOP_FAILED", e.message, null)
                    }
                }
                "stats" -> result.success(AudioService.stats())
                "isRunning" -> result.success(AudioService.isRunning())
                "requestNotificationPermission" -> {
                    requestNotificationPermissionIfNeeded()
                    result.success(true)
                }
                else -> result.notImplemented()
            }
        }
    }

    /**
     * Android 13+ needs the runtime POST_NOTIFICATIONS grant for the foreground
     * service notification to be visible. The service keeps running even if this
     * is denied, but the user won't see the persistent notification.
     */
    private fun requestNotificationPermissionIfNeeded() {
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.TIRAMISU &&
            checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) !=
            PackageManager.PERMISSION_GRANTED
        ) {
            requestPermissions(arrayOf(Manifest.permission.POST_NOTIFICATIONS), REQ_NOTIF)
        }
    }

    companion object {
        private const val CHANNEL = "audio_reciver/method"
        private const val REQ_NOTIF = 1001
    }
}
