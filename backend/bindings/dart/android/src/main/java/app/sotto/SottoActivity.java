package app.sotto;

import android.content.Context;
import android.media.AudioManager;
import android.os.Bundle;
import android.view.KeyEvent;
import io.flutter.embedding.android.FlutterActivity;
import io.flutter.embedding.engine.FlutterEngine;

/**
 * The activity for an app that keeps playing after it is closed. The Flutter engine, and with it the library, lives as long as this activity or
 * SottoService exists.
 */
public class SottoActivity extends FlutterActivity {
    private static FlutterEngine engine;
    private static int users;

    static void addUser() { users++; }
    static void removeUser() {
        if (--users > 0 || engine == null) return;
        engine.destroy(); // the isolate ends, which saves and closes the library
        engine = null;
    }

    @Override public FlutterEngine provideFlutterEngine(Context context) {
        if (engine == null) engine = new FlutterEngine(context.getApplicationContext());
        return engine;
    }
    @Override protected void onCreate(Bundle state) {
        addUser();
        super.onCreate(state);
    }
    // The key events of a wired headset arrive at the window, where Flutter consumes them once a text field was used. So they go to the media session
    // from here.
    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_HEADSETHOOK: case KeyEvent.KEYCODE_MEDIA_PLAY_PAUSE: case KeyEvent.KEYCODE_MEDIA_PLAY: case KeyEvent.KEYCODE_MEDIA_PAUSE:
            case KeyEvent.KEYCODE_MEDIA_STOP: case KeyEvent.KEYCODE_MEDIA_NEXT: case KeyEvent.KEYCODE_MEDIA_PREVIOUS:
                ((AudioManager) getSystemService(AUDIO_SERVICE)).dispatchMediaKeyEvent(event);
                return true;
            default: return super.dispatchKeyEvent(event);
        }
    }
    @Override protected void onDestroy() {
        super.onDestroy();
        removeUser();
    }
}
