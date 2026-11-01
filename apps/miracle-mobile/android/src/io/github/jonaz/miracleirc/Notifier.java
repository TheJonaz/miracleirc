// SPDX-License-Identifier: GPL-3.0-or-later

package io.github.jonaz.miracleirc;

import android.app.Activity;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Build;

/** What the C++ side calls, through JNI, to reach the system's notifications. */
public final class Notifier {
    static final String MENTIONS = "mentions";
    static final String CONNECTION = "connection";

    private Notifier() {}

    static void createChannels(Context context) {
        if (Build.VERSION.SDK_INT < 26) {
            return;
        }
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        manager.createNotificationChannel(new NotificationChannel(
                MENTIONS, "Mentions and private messages", NotificationManager.IMPORTANCE_HIGH));
        NotificationChannel quiet = new NotificationChannel(
                CONNECTION, "Connection", NotificationManager.IMPORTANCE_MIN);
        quiet.setShowBadge(false);
        manager.createNotificationChannel(quiet);
    }

    /** Tapping a notification brings the app back as it was. */
    static PendingIntent openApp(Context context) {
        Intent intent = context.getPackageManager()
                .getLaunchIntentForPackage(context.getPackageName());
        intent.setFlags(Intent.FLAG_ACTIVITY_SINGLE_TOP | Intent.FLAG_ACTIVITY_REORDER_TO_FRONT);
        return PendingIntent.getActivity(context, 0, intent,
                PendingIntent.FLAG_IMMUTABLE | PendingIntent.FLAG_UPDATE_CURRENT);
    }

    @SuppressWarnings("deprecation")
    static Notification.Builder builder(Context context, String channel) {
        return Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(context, channel)
                : new Notification.Builder(context);
    }

    /** A mention or a private message. One notification per sender, by id. */
    public static void notify(Context context, String title, String text, int id) {
        createChannels(context);
        Notification notification = builder(context, MENTIONS)
                .setSmallIcon(R.drawable.ic_notify)
                .setContentTitle(title)
                .setContentText(text)
                .setStyle(new Notification.BigTextStyle().bigText(text))
                .setAutoCancel(true)
                .setContentIntent(openApp(context))
                .build();
        context.getSystemService(NotificationManager.class).notify(id, notification);
    }

    /** The app is in front again: what was waiting has been seen. */
    public static void clearAll(Context context) {
        NotificationManager manager = context.getSystemService(NotificationManager.class);
        for (android.service.notification.StatusBarNotification shown :
                manager.getActiveNotifications()) {
            if (shown.getId() != ConnectionService.NOTIFICATION_ID) {
                manager.cancel(shown.getId());
            }
        }
    }

    /** Light status and navigation bar icons, for the app's dark bars. */
    public static void lightSystemBarIcons(final Activity activity) {
        if (Build.VERSION.SDK_INT < 30) {
            return;
        }
        activity.runOnUiThread(new Runnable() {
            @Override
            public void run() {
                android.view.WindowInsetsController controller =
                        activity.getWindow().getInsetsController();
                if (controller != null) {
                    controller.setSystemBarsAppearance(0,
                            android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS
                            | android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS);
                }
            }
        });
    }

    /** Android 13 and later ask before an app may post notifications. */
    public static void requestPermission(Activity activity) {
        if (Build.VERSION.SDK_INT >= 33
                && activity.checkSelfPermission("android.permission.POST_NOTIFICATIONS")
                        != PackageManager.PERMISSION_GRANTED) {
            activity.requestPermissions(
                    new String[] {"android.permission.POST_NOTIFICATIONS"}, 1);
        }
    }

    public static void startService(Context context, String text) {
        Intent intent = new Intent(context, ConnectionService.class);
        intent.putExtra("text", text);
        if (Build.VERSION.SDK_INT >= 26) {
            context.startForegroundService(intent);
        } else {
            context.startService(intent);
        }
    }

    public static void stopService(Context context) {
        context.stopService(new Intent(context, ConnectionService.class));
    }
}
