package app.sotto;

import android.content.ContentResolver;
import android.content.Context;
import android.content.SharedPreferences;
import android.database.Cursor;
import android.net.Uri;
import android.os.ParcelFileDescriptor;
import android.provider.DocumentsContract;
import android.provider.DocumentsContract.Document;
import android.security.keystore.KeyGenParameterSpec;
import android.security.keystore.KeyProperties;
import android.util.Base64;
import android.util.Log;
import java.io.FileNotFoundException;
import java.nio.charset.StandardCharsets;
import java.security.Key;
import java.security.KeyStore;
import java.util.Arrays;
import java.util.LinkedHashMap;
import java.util.Map;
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

    static int list(byte[] folder, long add, long to) {
        try {
            return list(text(folder), add, to);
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
