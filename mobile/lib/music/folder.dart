import 'dart:io';

import '../shared/texts.dart';

/// A folder of music as the user knows it.
///
/// Android names a folder that was picked by a link such as content://com.android.externalstorage.documents/tree/primary%3AMusic%2FJazz.
final class Folder {
  Folder(this.key) : path = _pathOf(key);

  /// How the library calls the memory of an Android phone and all its cards.
  static const everything = '/storage';
  bool get isEverything => key == everything;

  /// What the library calls it.
  final String key;
  final String path;

  String get name => isEverything ? Texts.folderAllMusic : path.split('/').lastWhere((part) => part.isNotEmpty, orElse: () => path);

  /// Whether it is certain that it is not there now. A folder that was picked cannot be asked.
  bool get isMissing => !isEverything && !key.startsWith('content:') && !Directory(key).existsSync();

  static String _pathOf(String key) {
    if (!key.startsWith('content:')) return key;
    final parts = Uri.parse(key).pathSegments, id = parts[parts.indexOf('tree') + 1], colon = id.indexOf(':');
    if (colon < 0) return id;
    final volume = id.substring(0, colon), place = id.substring(colon + 1);
    // The storage of the phone is "primary", a card has a number, and some apps give a whole path.
    return place.startsWith('/') ? place : (volume == 'primary' ? '/$place' : '${Texts.folderCard}/$place');
  }
}
