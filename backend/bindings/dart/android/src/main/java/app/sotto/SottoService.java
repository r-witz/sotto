package app.sotto;

import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.app.Service;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.drawable.Icon;
import android.media.AudioManager;
import android.media.MediaMetadata;
import android.media.session.MediaSession;
import android.media.session.PlaybackState;
import android.os.Build;
import android.os.Handler;
import android.os.IBinder;
import android.os.Looper;
import android.util.Log;
import java.util.Map;
import java.util.Objects;

/**
 * Keeps the app alive while music plays, and connects it to the system: lock screen, notification, headset buttons, audio focus, and unplugging a
 * headset. What it shows comes from Dart (lib/flutter.dart). What the user presses goes straight to the library (Native.command). Everything runs on
 * the main thread.
 */
public final class SottoService extends Service implements AudioManager.OnAudioFocusChangeListener {
    private static SottoService running;
    private static Map<String, Object> now; // from _show in lib/flutter.dart. Stays set after hide, for a service that is still starting
    private static boolean hidden;

    private MediaSession session;
    private AudioManager audio;
    private Object shownTrack, shownCover;
    private Bitmap cover;
    private boolean focused, resume, noisy; // resume: continue after a call. noisy: the receiver is registered

    // How long a paused app stays a foreground service. The system stops a background service after about a minute, and then a headset button could no
    // longer resume the music.
    private static final int PAUSED_MS = 10 * 60 * 1000;
    private final Handler later = new Handler(Looper.getMainLooper());
    private final Runnable letGo = () -> stopForeground(STOP_FOREGROUND_DETACH); // from then on the notification can be swiped away

    static void show(Context context, Map<String, Object> state) {
        now = state;
        hidden = false;
        if (running != null) running.update();
        else if (is("playing")) try {
            Intent start = new Intent(context, SottoService.class);
            if (Build.VERSION.SDK_INT >= 26) context.startForegroundService(start); else context.startService(start);
        } catch (IllegalStateException e) {
            Log.w("sotto", "started to play in the background: the system may stop it", e);
        }
    }
    static void hide() {
        hidden = true;
        if (running != null) running.stopSelf();
    }

    private static boolean is(String name) { return Boolean.TRUE.equals(now.get(name)); }
    private static long number(String name) { return ((Number) now.get(name)).longValue(); }
    private static String text(String name) { return (String) now.get(name); }

    private final BroadcastReceiver unplugged = new BroadcastReceiver() {
        @Override public void onReceive(Context context, Intent intent) { Native.command(Native.PLAYING, 0); }
    };

    @Override public void onCreate() {
        running = this;
        SottoActivity.addUser();
        audio = getSystemService(AudioManager.class);
        session = new MediaSession(this, "sotto");
        session.setCallback(new MediaSession.Callback() {
            @Override public void onPlay() { Native.command(Native.PLAYING, 1); }
            @Override public void onPause() { Native.command(Native.PLAYING, 0); }
            @Override public void onStop() { Native.command(Native.PLAYING, 0); }
            @Override public void onSkipToNext() { Native.command(Native.NEXT, 0); }
            @Override public void onSkipToPrevious() { Native.command(Native.PREVIOUS, 0); }
            @Override public void onSeekTo(long position) { Native.command(Native.SEEK, position); }
        });
        Intent open = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (open != null) session.setSessionActivity(PendingIntent.getActivity(this, 0, open, PendingIntent.FLAG_IMMUTABLE));
        session.setActive(true);
    }

    @Override public int onStartCommand(Intent intent, int flags, int id) {
        if (now == null) stopSelf(); // a button on a notification that an earlier process has left behind
        else if (intent != null && intent.hasExtra("command")) Native.command(intent.getIntExtra("command", 0), intent.getIntExtra("value", 0));
        else {
            foreground(); // startForegroundService requires this, whatever has happened since
            if (hidden) stopSelf(); else update();
        }
        return START_NOT_STICKY; // after a crash there is nothing to resume
    }

    private void update() {
        boolean playing = is("playing");
        if (!Objects.equals(shownCover, now.get("cover"))) {
            shownCover = now.get("cover");
            cover = shownCover == null ? null : BitmapFactory.decodeFile(text("cover"));
            shownTrack = null;
        }
        if (!Objects.equals(shownTrack, now.get("entry"))) {
            shownTrack = now.get("entry");
            session.setMetadata(new MediaMetadata.Builder()
                .putString(MediaMetadata.METADATA_KEY_TITLE, text("title")).putString(MediaMetadata.METADATA_KEY_ARTIST, text("artist"))
                .putString(MediaMetadata.METADATA_KEY_ALBUM, text("album")).putLong(MediaMetadata.METADATA_KEY_DURATION, number("length"))
                .putBitmap(MediaMetadata.METADATA_KEY_ALBUM_ART, cover).build());
        }
        // The system advances the position by itself from here.
        session.setPlaybackState(new PlaybackState.Builder()
            .setState(is("waiting") ? PlaybackState.STATE_BUFFERING : playing ? PlaybackState.STATE_PLAYING : PlaybackState.STATE_PAUSED, number("position"), playing ? 1 : 0)
            .setActions(PlaybackState.ACTION_PLAY | PlaybackState.ACTION_PAUSE | PlaybackState.ACTION_PLAY_PAUSE | PlaybackState.ACTION_STOP | PlaybackState.ACTION_SEEK_TO
                | (is("canNext") ? PlaybackState.ACTION_SKIP_TO_NEXT : 0) | (is("canPrevious") ? PlaybackState.ACTION_SKIP_TO_PREVIOUS : 0)).build());
        foreground();
        later.removeCallbacks(letGo);
        if (!playing && !resume) later.postDelayed(letGo, PAUSED_MS);
        focus(playing);
        if (playing != noisy) {
            if (playing) registerReceiver(unplugged, new IntentFilter(AudioManager.ACTION_AUDIO_BECOMING_NOISY)); else unregisterReceiver(unplugged);
            noisy = playing;
        }
    }

    // ---- Audio focus. Since Android 8 the system itself lowers our volume under a spoken message ----

    private void focus(boolean playing) {
        if (playing && (!focused || resume)) {
            resume = false;
            focused = audio.requestAudioFocus(this, AudioManager.STREAM_MUSIC, AudioManager.AUDIOFOCUS_GAIN) == AudioManager.AUDIOFOCUS_REQUEST_GRANTED;
            if (!focused) Native.command(Native.PLAYING, 0); // refused, for example during a call
        } else if (!playing && focused && !resume) {
            audio.abandonAudioFocus(this);
            focused = false;
        }
    }
    @Override public void onAudioFocusChange(int change) {
        if (change == AudioManager.AUDIOFOCUS_LOSS || change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT) {
            focused = resume = change == AudioManager.AUDIOFOCUS_LOSS_TRANSIENT && (is("playing") || resume);
            Native.command(Native.PLAYING, 0);
        } else if (change == AudioManager.AUDIOFOCUS_GAIN && resume) {
            resume = false;
            Native.command(Native.PLAYING, 1);
        }
    }

    // ---- The notification ----

    private void foreground() {
        try {
            startForeground(1, notification()); // uses the service type from the manifest
        } catch (IllegalStateException e) {
            Log.w("sotto", "started to play in the background: the system may stop it", e);
        }
    }
    private Notification.Action action(int icon, int command, int value) {
        Intent intent = new Intent(this, SottoService.class).putExtra("command", command).putExtra("value", value);
        PendingIntent pending = PendingIntent.getService(this, command * 2 + value, intent, PendingIntent.FLAG_IMMUTABLE);
        return new Notification.Action.Builder(Icon.createWithResource(this, icon), "", pending).build();
    }
    @SuppressWarnings("deprecation") private Notification notification() {
        Notification.Builder b;
        if (Build.VERSION.SDK_INT >= 26) {
            NotificationChannel channel = new NotificationChannel("sotto", text("channel"), NotificationManager.IMPORTANCE_LOW);
            channel.setShowBadge(false);
            getSystemService(NotificationManager.class).createNotificationChannel(channel);
            b = new Notification.Builder(this, "sotto");
        } else b = new Notification.Builder(this);
        boolean playing = is("playing");
        return b.setSmallIcon(R.drawable.sotto_playing).setContentTitle(text("title")).setContentText(text("artist")).setLargeIcon(cover)
            .setContentIntent(session.getController().getSessionActivity()).setVisibility(Notification.VISIBILITY_PUBLIC).setShowWhen(false).setOngoing(playing)
            .addAction(action(android.R.drawable.ic_media_previous, Native.PREVIOUS, 0))
            .addAction(playing ? action(android.R.drawable.ic_media_pause, Native.PLAYING, 0) : action(android.R.drawable.ic_media_play, Native.PLAYING, 1))
            .addAction(action(android.R.drawable.ic_media_next, Native.NEXT, 0))
            .setStyle(new Notification.MediaStyle().setMediaSession(session.getSessionToken()).setShowActionsInCompactView(0, 1, 2)).build();
    }

    // ---- The end ----

    @Override public void onTaskRemoved(Intent intent) { if (!is("playing")) stopSelf(); }
    @Override public void onDestroy() {
        running = null;
        later.removeCallbacks(letGo);
        audio.abandonAudioFocus(this);
        if (noisy) unregisterReceiver(unplugged);
        session.release();
        getSystemService(NotificationManager.class).cancel(1);
        SottoActivity.removeUser();
    }
    @Override public IBinder onBind(Intent intent) { return null; }
}
