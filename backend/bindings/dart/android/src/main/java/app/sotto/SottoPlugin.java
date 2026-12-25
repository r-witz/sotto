package app.sotto;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.ConnectivityManager;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.provider.Settings;
import android.util.Base64;
import androidx.annotation.NonNull;
import io.flutter.embedding.engine.plugins.FlutterPlugin;
import io.flutter.embedding.engine.plugins.activity.ActivityAware;
import io.flutter.embedding.engine.plugins.activity.ActivityPluginBinding;
import io.flutter.plugin.common.MethodCall;
import io.flutter.plugin.common.MethodChannel;
import io.flutter.plugin.common.PluginRegistry;
import java.io.File;
import java.security.KeyStore;
import java.util.Collections;
import java.util.HashMap;
import java.util.Map;

/** The Android side of lib/flutter.dart: the folders of the app, the folder picker, and the state that SottoService shows. */
public final class SottoPlugin extends BroadcastReceiver
    implements FlutterPlugin, ActivityAware, MethodChannel.MethodCallHandler, PluginRegistry.ActivityResultListener {
    private static final int PICK = 0x5077;
    private MethodChannel channel;
    private Context context;
    private ActivityPluginBinding activity;
    private MethodChannel.Result picking;

    @Override public void onAttachedToEngine(@NonNull FlutterPluginBinding binding) {
        context = Native.context = binding.getApplicationContext();
        channel = new MethodChannel(binding.getBinaryMessenger(), "app.sotto");
        channel.setMethodCallHandler(this);
        IntentFilter changes = new IntentFilter(ConnectivityManager.CONNECTIVITY_ACTION);
        changes.addAction(Intent.ACTION_POWER_CONNECTED);
        changes.addAction(Intent.ACTION_POWER_DISCONNECTED);
        context.registerReceiver(this, changes);
    }
    @Override public void onDetachedFromEngine(@NonNull FlutterPluginBinding binding) {
        context.unregisterReceiver(this);
        channel.setMethodCallHandler(null);
        SottoService.hide();
    }

    @Override public void onMethodCall(@NonNull MethodCall call, @NonNull MethodChannel.Result result) {
        switch (call.method) {
            case "prepare": result.success(prepare()); break;
            case "certificates": // slow, because Android reads every certificate it has
                new Thread(() -> {
                    String all = certificates();
                    new Handler(Looper.getMainLooper()).post(() -> result.success(all));
                }).start();
                break;
            case "opened": onReceive(context, null); result.success(null); break;
            case "show": SottoService.show(context, call.arguments()); result.success(null); break;
            case "hide": SottoService.hide(); result.success(null); break;
            case "pickFolder": pick(result); break;
            default: result.notImplemented();
        }
    }

    private Map<String, Object> prepare() {
        Map<String, Object> m = new HashMap<>();
        String name = Build.VERSION.SDK_INT >= 25 ? Settings.Global.getString(context.getContentResolver(), Settings.Global.DEVICE_NAME) : null;
        m.put("data", new File(context.getFilesDir(), "sotto").getPath());
        m.put("cache", new File(context.getCacheDir(), "sotto").getPath());
        m.put("device", name == null || name.isEmpty() ? Build.MODEL : name);
        return m;
    }

    /** The certificates that the user has added to the device, for example for a server at home. Dart only knows those of the system. */
    private static String certificates() {
        StringBuilder all = new StringBuilder();
        try {
            KeyStore store = KeyStore.getInstance("AndroidCAStore");
            store.load(null);
            for (String name : Collections.list(store.aliases())) if (name.startsWith("user:"))
                all.append("-----BEGIN CERTIFICATE-----\n").append(Base64.encodeToString(store.getCertificate(name).getEncoded(), Base64.DEFAULT)).append("-----END CERTIFICATE-----\n");
        } catch (Exception e) { // continue without them
        }
        return all.toString();
    }

    /** Called when the network connection or the charger has changed. */
    @Override public void onReceive(Context any, Intent intent) {
        Native.command(Native.METERED, context.getSystemService(ConnectivityManager.class).isActiveNetworkMetered() ? 1 : 0);
        Native.command(Native.CHARGING, context.getSystemService(BatteryManager.class).isCharging() ? 1 : 0);
    }

    // ---- Choosing a folder ----

    private void pick(MethodChannel.Result result) {
        if (activity == null || picking != null) { result.success(null); return; }
        picking = result;
        try {
            activity.getActivity().startActivityForResult(new Intent(Intent.ACTION_OPEN_DOCUMENT_TREE), PICK);
        } catch (ActivityNotFoundException e) {
            picked(null);
        }
    }
    private void picked(String folder) {
        MethodChannel.Result to = picking;
        picking = null;
        if (to != null) to.success(folder);
    }
    @Override public boolean onActivityResult(int request, int code, Intent data) {
        if (request != PICK) return false;
        Uri folder = code == Activity.RESULT_OK && data != null ? data.getData() : null;
        if (folder != null) context.getContentResolver().takePersistableUriPermission(folder, Intent.FLAG_GRANT_READ_URI_PERMISSION);
        picked(folder == null ? null : folder.toString());
        return true;
    }

    @Override public void onAttachedToActivity(@NonNull ActivityPluginBinding binding) {
        activity = binding;
        binding.addActivityResultListener(this);
    }
    @Override public void onDetachedFromActivity() {
        activity.removeActivityResultListener(this);
        activity = null;
        picked(null);
    }
    @Override public void onReattachedToActivityForConfigChanges(@NonNull ActivityPluginBinding binding) { onAttachedToActivity(binding); }
    @Override public void onDetachedFromActivityForConfigChanges() {
        activity.removeActivityResultListener(this);
        activity = null;
    }
}
