package app.sotto;

import android.content.ContentResolver;
import android.content.ContentUris;
import android.content.Context;
import android.content.SharedPreferences;
import android.content.pm.PackageManager;
import android.content.res.AssetFileDescriptor;
import android.database.Cursor;
import android.graphics.Point;
import android.net.Uri;
import android.os.Build;
import android.os.Bundle;
import android.os.Environment;
import android.os.ParcelFileDescriptor;
import android.Manifest;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.provider.MediaStore;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import android.util.Log;
import java.io.File;
import java.io.FileNotFoundException;
import java.nio.charset.StandardCharsets;
import java.security.Key;
import java.security.KeyStore;
import java.util.Arrays;
import java.util.HashSet;
import java.util.LinkedHashMap;
import java.util.Map;
import java.util.Set;
import javax.crypto.Cipher;
import javax.crypto.KeyGenerator;
import javax.crypto.spec.GCMParameterSpec;

/**
 * The parts of Android that native/android.c needs: folders that the user chose, and storage for secrets. Called from threads of the C library.
 * Text is passed as UTF-8 bytes, because the strings of JNI are not UTF-8 for characters such as emoji.
 */
final class Native {
    static final int PLAYING = 0, NEXT = 1, PREVIOUS = 2, SEEK = 3, METERED = 4, CHARGING = 5; // as in native/sotto_dart.h
    private static final int NOT_FOUND = -4, NOT_ALLOWED = -5, NO_CONNECTION = -7; // as in sotto_problem

    static Context context;

    static { System.loadLibrary("sotto_dart"); }

    static native void command(int command, long value);
    private static native void add(long add, long to, byte[] path, boolean isFolder, long size, long modified);

    // ---- Folders. A path is the URI of the chosen tree followed by the names below it: content://AUTHORITY/tree/ID/Artist/Album/01.flac ----

    private static final String[] COLUMNS = { Document.COLUMN_DOCUMENT_ID, Document.COLUMN_DISPLAY_NAME, Document.COLUMN_MIME_TYPE, Document.COLUMN_SIZE,
        Document.COLUMN_LAST_MODIFIED };

    // The document ids of the paths listed most recently, for providers whose ids cannot be derived from the path.
    private static final Map<String, String> ids = new LinkedHashMap<String, String>(16, 0.75f, true) {
        @Override protected boolean removeEldestEntry(Map.Entry<String, String> eldest) { return size() > 5000; }
    };

    private static int endOfTree(String path) {
        int end = path.indexOf('/', path.indexOf("/tree/") + 6);
        return end < 0 ? path.length() : end;
    }
    private static Uri tree(String path) { return Uri.parse(path.substring(0, endOfTree(path))); }

    private static String id(String path) throws FileNotFoundException {
        int end = endOfTree(path);
        Uri tree = tree(path);
        String root = DocumentsContract.getTreeDocumentId(tree);
        if (path.length() == end) return root;
        // For internal storage and SD cards the id of a document is its path.
        if ("com.android.externalstorage.documents".equals(tree.getAuthority())) return root.endsWith(":") ? root + path.substring(end + 1) : root + path.substring(end);
        String known;
        synchronized (ids) { known = ids.get(path); }
        if (known == null) {
            list(path.substring(0, path.lastIndexOf('/')), 0, 0);
            synchronized (ids) { known = ids.get(path); }
        }
        if (known == null) throw new FileNotFoundException(path);
        return known;
    }

    // Passes every entry of a folder to add. With add 0 it only fills the map of ids.
    private static int list(String folder, long add, long to) throws FileNotFoundException {
        ContentResolver resolver = context.getContentResolver();
        Uri tree = tree(folder);
        try (Cursor c = resolver.query(DocumentsContract.buildChildDocumentsUriUsingTree(tree, id(folder)), COLUMNS, null, null, null)) {
            if (c == null) { // the folder is gone, or its provider does not answer
                try (Cursor root = resolver.query(DocumentsContract.buildDocumentUriUsingTree(tree, DocumentsContract.getTreeDocumentId(tree)), COLUMNS, null, null, null)) {
                    return root != null && root.moveToFirst() ? NOT_FOUND : NOT_ALLOWED;
                }
            }
            while (c.moveToNext()) {
                String name = c.getString(1);
                if (name == null || name.indexOf('/') >= 0) continue;
                String path = folder + "/" + name;
                synchronized (ids) { ids.put(path, c.getString(0)); }
                if (add != 0) add(add, to, bytes(path), Document.MIME_TYPE_DIR.equals(c.getString(2)), c.getLong(3), c.getLong(4) / 1000);
            }
            // A cloud provider may return a partial list while it is still loading. Files that are missing from it are not gone.
            boolean whole = !c.getExtras().getBoolean(DocumentsContract.EXTRA_LOADING) && c.getExtras().getString(DocumentsContract.EXTRA_ERROR) == null;
            return whole ? 0 : NO_CONNECTION;
        }
    }

    // ---- All music of the device ----

    static final String MUSIC = Build.VERSION.SDK_INT >= 33 ? Manifest.permission.READ_MEDIA_AUDIO : Manifest.permission.READ_EXTERNAL_STORAGE;

    static boolean mayReadMusic() { return context.checkSelfPermission(MUSIC) == PackageManager.PERMISSION_GRANTED; }

    // Passes the memory of the device and every card to add. A card that is not there now is passed too: then its tracks stay.
    private static int volumes(long add, long to) {
        if (!mayReadMusic()) return NOT_ALLOWED; // Android would show folders without files, and all tracks would seem to be deleted
        SharedPreferences kept = context.getSharedPreferences("sotto_volumes", Context.MODE_PRIVATE);
        Set<String> all = new HashSet<>(kept.getStringSet("cards", new HashSet<>()));
        for (File own : context.getExternalFilesDirs(null)) { // /storage/1A2B-3C4D/Android/data/...
            String path = own == null ? "" : own.getPath();
            if (path.startsWith("/storage/") && !path.startsWith("/storage/emulated/")) all.add(path.substring(0, path.indexOf('/', 9)));
        }
        kept.edit().putStringSet("cards", all).apply();
        all.add(Environment.getExternalStorageDirectory().getPath());
        for (String volume : all) add(add, to, bytes(volume), true, 0, 0);
        return 0;
    }

    static int list(byte[] folder, long add, long to) {
        try {
            String path = text(folder);
            return path.equals("/storage") ? volumes(add, to) : list(path, add, to);
        } catch (FileNotFoundException e) {
            return NOT_FOUND;
        } catch (Exception e) {
            Log.w("sotto", "a folder cannot be listed", e);
            return NOT_ALLOWED;
        }
    }

    /** Returns a file descriptor that the caller has to close, or -1. */
    static int open(byte[] file) {
        String path = text(file);
        try (ParcelFileDescriptor f = context.getContentResolver().openFileDescriptor(DocumentsContract.buildDocumentUriUsingTree(tree(path), id(path)), "r")) {
            return f == null ? -1 : f.detachFd();
        } catch (Exception e) {
            return -1;
        }
    }

    /** The same for a picture beside the music that this app may not open. Android gives it as the picture of a track of its folder. */
    static int picture(byte[] file) {
        String path = text(file), folder = path.substring(0, path.lastIndexOf('/') + 1);
        ContentResolver resolver = context.getContentResolver();
        Uri tracks = MediaStore.Audio.Media.EXTERNAL_CONTENT_URI;
        String[] columns = { MediaStore.Audio.Media._ID, MediaStore.Audio.Media.DATA }, between = { folder, folder.substring(0, folder.length() - 1) + "0" }; // 0 follows /
        Bundle size = new Bundle();
        size.putParcelable(ContentResolver.EXTRA_SIZE, new Point(2048, 2048));
        try (Cursor c = resolver.query(tracks, columns, MediaStore.Audio.Media.DATA + " > ? AND " + MediaStore.Audio.Media.DATA + " < ?", between, null)) {
            while (c != null && c.moveToNext()) {
                if (c.getString(1).lastIndexOf('/') + 1 != folder.length()) continue; // in a folder below
                try (AssetFileDescriptor f = resolver.openTypedAssetFileDescriptor(ContentUris.withAppendedId(tracks, c.getLong(0)), "image/*", size)) {
                    return f == null ? -1 : f.getParcelFileDescriptor().detachFd();
                }
            }
        } catch (Exception e) { // Android has not indexed the folder, or cannot read the picture
        }
        return -1;
    }

    // ---- Secrets: in the preferences of the app, encrypted with a key that never leaves the device ----

    private static SharedPreferences secrets() { return context.getSharedPreferences("sotto_secrets", Context.MODE_PRIVATE); }

    private static Key key() throws Exception {
        KeyStore store = KeyStore.getInstance("AndroidKeyStore");
        store.load(null);
        Key key = store.getKey("sotto", null);
        if (key != null) return key;
        KeyGenerator generator = KeyGenerator.getInstance(KeyProperties.KEY_ALGORITHM_AES, "AndroidKeyStore");
        generator.init(new KeyGenParameterSpec.Builder("sotto", KeyProperties.PURPOSE_ENCRYPT | KeyProperties.PURPOSE_DECRYPT)
            .setBlockModes(KeyProperties.BLOCK_MODE_GCM).setEncryptionPaddings(KeyProperties.ENCRYPTION_PADDING_NONE).setKeySize(256).build());
        return generator.generateKey();
    }

    /** Returns null when there is none, or when it comes from another device through a backup and cannot be decrypted. */
    static synchronized byte[] secret(byte[] name) {
        String kept = secrets().getString(text(name), null);
        if (kept == null) return null;
        try {
            byte[] all = Base64.decode(kept, Base64.NO_WRAP);
            Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
            cipher.init(Cipher.DECRYPT_MODE, key(), new GCMParameterSpec(128, all, 0, 12));
            return cipher.doFinal(all, 12, all.length - 12);
        } catch (Exception e) {
            Log.w("sotto", "a secret cannot be read", e);
            return null;
        }
    }

    static synchronized void keep(byte[] name, byte[] value) {
        try {
            String kept = null;
            if (value != null) {
                Cipher cipher = Cipher.getInstance("AES/GCM/NoPadding");
                cipher.init(Cipher.ENCRYPT_MODE, key());
                byte[] locked = cipher.doFinal(value), all = Arrays.copyOf(cipher.getIV(), 12 + locked.length);
                System.arraycopy(locked, 0, all, 12, locked.length);
                kept = Base64.encodeToString(all, Base64.NO_WRAP);
            }
            secrets().edit().putString(text(name), kept).commit(); // null removes it
        } catch (Exception e) {
            Log.w("sotto", "a secret cannot be kept", e); // the user then has to sign in again at the next start
        }
    }

    private static String text(byte[] bytes) { return new String(bytes, StandardCharsets.UTF_8); }
    private static byte[] bytes(String text) { return text.getBytes(StandardCharsets.UTF_8); }

    private Native() {}
}
