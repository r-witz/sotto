// Secrets on iOS and macOS, stored in the keychain. Files need no code here: they are plain files, and ios/Classes/SottoPlugin.swift opens the folders
// that the user chose.
//
// This file has NEVER BEEN BUILT OR RUN, for lack of a Mac.
#include "sotto_dart.h"
#include <Security/Security.h>
#include <string.h>

static CFMutableDictionaryRef item(const char *key) { // NULL when out of memory, or when key is not UTF-8
    CFStringRef name = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    CFMutableDictionaryRef d = name ? CFDictionaryCreateMutable(NULL, 0, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks) : NULL;
    if (d) {
        CFDictionarySetValue(d, kSecClass, kSecClassGenericPassword);
        CFDictionarySetValue(d, kSecAttrService, CFSTR("sotto"));
        CFDictionarySetValue(d, kSecAttrAccount, name);
    }
    if (name) CFRelease(name);
    return d;
}
static int32_t secret_get(void *user, const char *key, char *value, size_t size) {
    CFMutableDictionaryRef d = item(key);
    CFTypeRef found = NULL;
    int32_t n = -1;
    (void)user;
    if (!d) return -1;
    CFDictionarySetValue(d, kSecReturnData, kCFBooleanTrue);
    if (!SecItemCopyMatching(d, &found) && found) {
        CFIndex all = CFDataGetLength(found);
        CFDataGetBytes(found, CFRangeMake(0, (size_t)all < size ? all : (CFIndex)size), (UInt8 *)value);
        n = (int32_t)all;
    }
    if (found) CFRelease(found);
    CFRelease(d);
    return n;
}
static void secret_set(void *user, const char *key, const char *value) {
    CFMutableDictionaryRef d = item(key);
    (void)user;
    if (!d) return;
    SecItemDelete(d);
    CFDataRef data = value ? CFDataCreate(NULL, (const UInt8 *)value, (CFIndex)strlen(value)) : NULL;
    if (data) {
        CFDictionarySetValue(d, kSecValueData, data);
        // Readable while the phone is locked, because music keeps playing then. Never copied to another device.
        CFDictionarySetValue(d, kSecAttrAccessible, kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly);
        SecItemAdd(d, NULL);
        CFRelease(data);
    }
    CFRelease(d);
}

void sotto_dart_phone(sotto_host *host) {
    host->secret_get = secret_get;
    host->secret_set = secret_set;
}
