import 'package:sotto/flutter.dart' show Phone;

/// What the app asks of the device it runs on.
class Device {
  const Device();

  /// Lets the user choose a folder of music. null: none was chosen.
  Future<String?> pickFolder() => Phone.pickFolder();

  /// Opens a link in the browser. False: there is none.
  Future<bool> open(String link) async => false;
}
