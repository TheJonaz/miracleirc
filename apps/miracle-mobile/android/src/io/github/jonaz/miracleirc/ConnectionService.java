// SPDX-License-Identifier: GPL-3.0-or-later

package io.github.jonaz.miracleirc;

import android.app.Notification;
import android.app.Service;
import android.content.Intent;
import android.content.pm.ServiceInfo;
import android.os.Build;
import android.os.IBinder;
import android.os.PowerManager;

/**
 * Does nothing but exist. A running foreground service is what tells Android
 * the app is in use while it is out of sight, so the process — and the IRC
 * connections living in it — is not frozen or killed. The quiet notification
 * it must show doubles as the connection status.
 */
public class ConnectionService extends Service {
    static final int NOTIFICATION_ID = 1;
    private PowerManager.WakeLock wakeLock;

    @Override
    public int onStartCommand(Intent intent, int flags, int startId) {
        Notifier.createChannels(this);
        String text = intent != null ? intent.getStringExtra("text") : null;
        Notification notification = Notifier.builder(this, Notifier.CONNECTION)
                .setSmallIcon(R.drawable.ic_notify)
                .setContentTitle("MiracleIRC")
                .setContentText(text != null ? text : "Connected")
                .setOngoing(true)
                .setContentIntent(Notifier.openApp(this))
                .build();
        if (Build.VERSION.SDK_INT >= 34) {
            startForeground(NOTIFICATION_ID, notification,
                    ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE);
        } else {
            startForeground(NOTIFICATION_ID, notification);
        }
        if (wakeLock == null) {
            // A partial lock: the screen may sleep, the CPU may not, or the
            // connection misses the server's PINGs and is dropped.
            PowerManager power = (PowerManager) getSystemService(POWER_SERVICE);
            wakeLock = power.newWakeLock(PowerManager.PARTIAL_WAKE_LOCK, "MiracleIRC:connection");
            wakeLock.setReferenceCounted(false);
            wakeLock.acquire();
        }
        return START_STICKY;
    }

    @Override
    public void onDestroy() {
        if (wakeLock != null && wakeLock.isHeld()) {
            wakeLock.release();
        }
        wakeLock = null;
        super.onDestroy();
    }

    @Override
    public IBinder onBind(Intent intent) {
        return null;
    }
}
