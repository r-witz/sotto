import 'dart:io';

import 'package:sotto/flutter.dart' show Phone;

/// What the app asks of the device it runs on.
class Device {
  const Device();

  /// Lets the user choose a folder of music. null: none was chosen.
  Future<String?> pickFolder() => Phone.pickFolder();

  /// Whether there is a way to read all music without choosing folders. Only Android has one.
  bool get hasAllMusic => Platform.isAndroid;

  /// Asks whether the app may read all music, and returns the folder that stands for it. null: it may not.
  Future<String?> askForAllMusic() => Phone.askForMusic();

  /// Opens a link in the browser. False: there is none.
  Future<bool> open(String link) => Phone.openLink(link);
}
