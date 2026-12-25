/// The Sotto library for Dart: music library, player and pictures. The app only draws.
///
/// Start with [Sotto.open]. Every call returns at once and may be made while drawing. Work that takes longer ends in an [Event].
library;

export 'src/sotto.dart' hide pictureOf, showOnLockScreen;
export 'src/types.dart';
