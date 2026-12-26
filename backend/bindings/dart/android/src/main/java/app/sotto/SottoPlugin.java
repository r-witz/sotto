package app.sotto;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.IntentFilter;
import android.net.ConnectivityManager;
import android.net.Network;
import android.net.NetworkCapabilities;
import android.net.Uri;
import android.os.BatteryManager;
import android.os.Build;
import android.os.Handler;
import android.os.Looper;
import android.os.PowerManager;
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
    implements FlutterPlugin, ActivityAware, MethodChannel.MethodCallHandler, PluginRegistry.ActivityResultListener,
    PluginRegistry.RequestPermissionsResultListener {
    private static final int PICK = 0x5077, ASK = 0x5078;
    private MethodChannel channel;
    private Context context;
    private ActivityPluginBinding activity;
    private MethodChannel.Result picking, asking;
    private PowerManager.OnThermalStatusChangedListener warm; // from Android 10
    private boolean metered;
    /** A connection can also become metered while it lasts. This is called on a thread of Android. */
    private final ConnectivityManager.NetworkCallback connection = new ConnectivityManager.NetworkCallback() {
        @Override public void onCapabilitiesChanged(@NonNull Network network, @NonNull NetworkCapabilities can) {
            boolean now = !can.hasCapability(NetworkCapabilities.NET_CAPABILITY_NOT_METERED);
            synchronized (this) {
                if (now == metered) return; // this comes often, for example with the strength of the signal
                metered = now;
                tellMetered();
            }
        }
    };
    private void tellMetered() { synchronized (connection) { Native.command(Native.METERED, metered ? 1 : 0); } }

    @Override public void onAttachedToEngine(@NonNull FlutterPluginBinding binding) {
        context = Native.context = binding.getApplicationContext();
        channel = new MethodChannel(binding.getBinaryMessenger(), "app.sotto");
        channel.setMethodCallHandler(this);
        ConnectivityManager connections = context.getSystemService(ConnectivityManager.class);
        metered = connections.isActiveNetworkMetered();
        connections.registerDefaultNetworkCallback(connection);
        IntentFilter changes = new IntentFilter(BatteryManager.ACTION_CHARGING); // ACTION_POWER_CONNECTED comes too early: isCharging() is still false then
        changes.addAction(BatteryManager.ACTION_DISCHARGING);
        context.registerReceiver(this, changes);
        if (Build.VERSION.SDK_INT >= 29) context.getSystemService(PowerManager.class).addThermalStatusListener(warm = status -> charging());
    }
    @Override public void onDetachedFromEngine(@NonNull FlutterPluginBinding binding) {
        context.getSystemService(ConnectivityManager.class).unregisterNetworkCallback(connection);
        context.unregisterReceiver(this);
        if (Build.VERSION.SDK_INT >= 29) context.getSystemService(PowerManager.class).removeThermalStatusListener(warm);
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
            case "opened": tellMetered(); charging(); result.success(null); break;
            case "show": SottoService.show(context, call.arguments()); result.success(null); break;
            case "hide": SottoService.hide(); result.success(null); break;
            case "pickFolder": pick(result); break;
            case "askForMusic": ask(result); break;
            case "openLink": result.success(open(call.arguments())); break;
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

    /** Called when the charger has changed. */
    @Override public void onReceive(Context any, Intent intent) { charging(); }
    /** The loudness of tracks is measured while the phone charges, but not while it is warm. */
    private void charging() {
        boolean cool = Build.VERSION.SDK_INT < 29 || context.getSystemService(PowerManager.class).getCurrentThermalStatus() < PowerManager.THERMAL_STATUS_MODERATE;
        Native.command(Native.CHARGING, cool && context.getSystemService(BatteryManager.class).isCharging() ? 1 : 0);
    }

    private boolean open(String link) {
        try {
            context.startActivity(new Intent(Intent.ACTION_VIEW, Uri.parse(link)).addFlags(Intent.FLAG_ACTIVITY_NEW_TASK));
            return true;
        } catch (ActivityNotFoundException e) {
            return false;
        }
    }

    // ---- All music of the device ----

    private void ask(MethodChannel.Result result) {
        if (Native.mayReadMusic()) { result.success("/storage"); return; }
        if (activity == null || asking != null) { result.success(null); return; }
        asking = result;
        activity.getActivity().requestPermissions(new String[] { Native.MUSIC }, ASK);
    }
    private void answered() {
        MethodChannel.Result to = asking;
        asking = null;
        if (to != null) to.success(Native.mayReadMusic() ? "/storage" : null);
    }
    @Override public boolean onRequestPermissionsResult(int request, @NonNull String[] permissions, @NonNull int[] results) {
        if (request != ASK) return false;
        answered();
        return true;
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
        binding.addRequestPermissionsResultListener(this);
    }
    @Override public void onDetachedFromActivity() {
        onDetachedFromActivityForConfigChanges();
        picked(null);
        answered();
    }
    @Override public void onReattachedToActivityForConfigChanges(@NonNull ActivityPluginBinding binding) { onAttachedToActivity(binding); }
    @Override public void onDetachedFromActivityForConfigChanges() {
        activity.removeActivityResultListener(this);
        activity.removeRequestPermissionsResultListener(this);
        activity = null;
    }
}
