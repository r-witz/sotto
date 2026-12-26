// Files and secrets on Android, which are only accessible through Java (app.sotto.Native).
//
// Paths that begin with content:// are folders that the user chose (DocumentsContract). Java lists them and opens their files; reading then uses the file
// descriptor directly. /storage stands for all music of the device: Java lists the memory and the cards. All other paths are plain files. Text is passed as bytes, because the strings of JNI are not UTF-8 for characters such as emoji.
#include "sotto_dart.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <pthread.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <unistd.h>

static JavaVM *vm;
static jclass java;
static jmethodID java_list, java_open, java_picture, java_secret, java_keep;
static pthread_key_t attached;

static void detach(void *any) { (void)any; (*vm)->DetachCurrentThread(vm); }

JNIEXPORT jint JNI_OnLoad(JavaVM *of, void *reserved) { // called by System.loadLibrary in app.sotto.Native
    JNIEnv *e;
    (void)reserved;
    if ((*of)->GetEnv(of, (void **)&e, JNI_VERSION_1_6)) return JNI_ERR;
    jclass c = (*e)->FindClass(e, "app/sotto/Native");
    if (!c || pthread_key_create(&attached, detach)) return JNI_ERR;
    java_list = (*e)->GetStaticMethodID(e, c, "list", "([BJJ)I");
    java_open = (*e)->GetStaticMethodID(e, c, "open", "([B)I");
    java_picture = (*e)->GetStaticMethodID(e, c, "picture", "([B)I");
    java_secret = (*e)->GetStaticMethodID(e, c, "secret", "([B)[B");
    java_keep = (*e)->GetStaticMethodID(e, c, "keep", "([B[B)V");
    if (!java_list || !java_open || !java_picture || !java_secret || !java_keep) return JNI_ERR;
    java = (*e)->NewGlobalRef(e, c);
    vm = of;
    return JNI_VERSION_1_6;
}

// Every use of Java stands between begin and end. begin attaches the thread if necessary and returns NULL when there is no Java; end frees the local
// references.
static JNIEnv *begin(void) {
    JNIEnv *e = NULL;
    if (!vm) return NULL;
    if ((*vm)->GetEnv(vm, (void **)&e, JNI_VERSION_1_6)) {
        char name[16] = "";
        prctl(PR_GET_NAME, name);
        if ((*vm)->AttachCurrentThread(vm, &e, &(JavaVMAttachArgs){ JNI_VERSION_1_6, name, NULL })) return NULL; // without a name, Java gives it one
        pthread_setspecific(attached, e); // detaches it when the thread ends
    }
    if (!(*e)->PushLocalFrame(e, 8)) return e;
    (*e)->ExceptionClear(e);
    return NULL;
}
static void end(JNIEnv *e) {
    (*e)->ExceptionClear(e); // app.sotto.Native catches its own exceptions; this is for running out of memory
    (*e)->PopLocalFrame(e, NULL);
}
static jbyteArray bytes(JNIEnv *e, const char *text) {
    jsize n = (jsize)strlen(text);
    jbyteArray b = (*e)->NewByteArray(e, n);
    if (b) (*e)->SetByteArrayRegion(e, b, 0, n, (const jbyte *)text);
    return b;
}

// ---- Files ----
static int is_document(const char *path) { return !strncmp(path, "content://", 10); }

JNIEXPORT void JNICALL Java_app_sotto_Native_add(JNIEnv *e, jclass c, jlong add, jlong to, jbyteArray path, jboolean is_folder, jlong size, jlong modified) {
    char text[4096];
    jsize n = (*e)->GetArrayLength(e, path);
    (void)c;
    if (n >= (jsize)sizeof text) return;
    (*e)->GetByteArrayRegion(e, path, 0, n, (jbyte *)text);
    text[n] = 0;
    if (strlen(text) == (size_t)n) ((sotto_file_add)(intptr_t)add)((void *)(intptr_t)to, text, is_folder, size > 0 ? (uint64_t)size : 0, modified);
}
// The top folder of the memory of the device or of a card: /storage/emulated/0, /storage/1A2B-3C4D.
static int is_volume(const char *path) {
    if (strncmp(path, "/storage/", 9)) return 0;
    path += strncmp(path + 9, "emulated/", 9) ? 9 : 18;
    return *path && !strchr(path, '/');
}
// Sounds that are not music, in the folders that Android has for them, and the files of other apps.
static int is_no_music(const char *name) {
    static const char *const names[] = { "Android", "Alarms", "Audiobooks", "Notifications", "Podcasts", "Recordings", "Ringtones" };
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) if (!strcmp(name, names[i])) return 1;
    return 0;
}
static int is_picture(const char *name) {
    static const char *const endings[] = { ".jpg", ".jpeg", ".png", ".webp" };
    const char *end = strrchr(name, '.');
    for (size_t i = 0; end && i < sizeof endings / sizeof *endings; i++) if (!strcasecmp(end, endings[i])) return 1;
    return 0;
}
// With the permission for music, Android 13 and later leave pictures out of a folder and do not open them. They still say
// that a picture is there when asked for its name, in any case of its letters. file_open gets it through a track beside it.
static void hidden_cover(DIR *d, const char *folder, sotto_file_add add, void *to) {
    static const char *const names[] = { "cover.jpg", "folder.jpg", "front.jpg", "cover.png", "folder.png", "front.png", "cover.jpeg", "albumart.jpg", "album.jpg" };
    char path[4096];
    struct stat t;
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        if (fstatat(dirfd(d), names[i], &t, 0) || !S_ISREG(t.st_mode)) continue;
        if (snprintf(path, sizeof path, "%s/%s", folder, names[i]) < (int)sizeof path) add(to, path, 0, (uint64_t)t.st_size, t.st_mtime);
        return;
    }
}
static int32_t list_folder(const char *folder, sotto_file_add add, void *to) {
    DIR *d = opendir(folder);
    int volume = is_volume(folder);
    if (!d) return volume ? 1 : errno == ENOENT || errno == ENOTDIR ? SOTTO_NOT_FOUND : SOTTO_NOT_ALLOWED; // 1: the card is out
    char path[4096];
    struct stat t;
    int files = 0, pictures = 0;
    errno = 0;
    for (struct dirent *f; (f = readdir(d)); errno = 0) {
        if (!strcmp(f->d_name, ".") || !strcmp(f->d_name, "..") || (volume && is_no_music(f->d_name)) || fstatat(dirfd(d), f->d_name, &t, 0)) continue;
        files += S_ISREG(t.st_mode) != 0;
        pictures += is_picture(f->d_name);
        if (snprintf(path, sizeof path, "%s/%s", folder, f->d_name) < (int)sizeof path) add(to, path, S_ISDIR(t.st_mode), (uint64_t)t.st_size, t.st_mtime);
    }
    int32_t problem = errno ? SOTTO_NOT_ALLOWED : SOTTO_OK;
    if (files && !pictures) hidden_cover(d, folder, add, to);
    closedir(d);
    return problem;
}
static int32_t file_list(void *user, const char *folder, sotto_file_add add, void *to) {
    (void)user;
    if (!is_document(folder) && strcmp(folder, "/storage")) return list_folder(folder, add, to);
    JNIEnv *e = begin();
    if (!e) return SOTTO_NOT_SUPPORTED;
    jbyteArray b = bytes(e, folder);
    int32_t problem = b ? (*e)->CallStaticIntMethod(e, java, java_list, b, (jlong)(intptr_t)add, (jlong)(intptr_t)to) : SOTTO_NO_MEMORY;
    if ((*e)->ExceptionCheck(e)) problem = SOTTO_NO_MEMORY;
    end(e);
    return problem;
}
// A file handle is the descriptor plus 1, so that it is never NULL.
static void *file_open(void *user, const char *path, uint64_t *size) {
    (void)user;
    int fd = is_document(path) ? -1 : open(path, O_RDONLY | O_CLOEXEC);
    struct stat t;
    if (fd < 0 && (is_document(path) || is_picture(path))) {
        JNIEnv *e = begin();
        if (!e) return NULL;
        jbyteArray b = bytes(e, path);
        if (b) fd = (*e)->CallStaticIntMethod(e, java, is_document(path) ? java_open : java_picture, b);
        if ((*e)->ExceptionCheck(e)) fd = -1;
        end(e);
    }
    if (fd < 0) return NULL;
    if (fstat(fd, &t) || !S_ISREG(t.st_mode)) { close(fd); return NULL; } // a pipe from a cloud provider cannot be read from the middle
    *size = (uint64_t)t.st_size;
    return (void *)((intptr_t)fd + 1);
}
static int64_t file_read(void *user, void *file, uint64_t offset, void *buffer, size_t size) {
    ssize_t n;
    (void)user;
    do n = pread64((int)((intptr_t)file - 1), buffer, size, (off64_t)offset); while (n < 0 && errno == EINTR);
    return n;
}
static void file_close(void *user, void *file) { (void)user; close((int)((intptr_t)file - 1)); }

// ---- Secrets ----
static int32_t secret_get(void *user, const char *key, char *value, size_t size) {
    JNIEnv *e = begin();
    (void)user;
    if (!e) return -1;
    jbyteArray k = bytes(e, key), v = k ? (*e)->CallStaticObjectMethod(e, java, java_secret, k) : NULL;
    if ((*e)->ExceptionCheck(e)) v = NULL;
    jsize n = v ? (*e)->GetArrayLength(e, v) : -1;
    if (n > 0) (*e)->GetByteArrayRegion(e, v, 0, (size_t)n < size ? n : (jsize)size, (jbyte *)value);
    end(e);
    return n;
}
static void secret_set(void *user, const char *key, const char *value) {
    JNIEnv *e = begin();
    (void)user;
    if (!e) return;
    jbyteArray k = bytes(e, key), v = k && value ? bytes(e, value) : NULL;
    if (k && (v || !value)) (*e)->CallStaticVoidMethod(e, java, java_keep, k, v);
    end(e);
}

void sotto_dart_phone(sotto_host *host) {
    static const sotto_files files = { file_list, file_open, file_read, file_close };
    host->files = &files;
    if (!vm) return; // without app.sotto.Native the library keeps its secrets in a file
    host->secret_get = secret_get;
    host->secret_set = secret_set;
}

JNIEXPORT void JNICALL Java_app_sotto_Native_command(JNIEnv *e, jclass c, jint command, jlong value) { (void)e; (void)c; sotto_dart_command(command, value); }
