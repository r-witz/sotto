import 'package:sotto/sotto.dart';

/// The sources in the order in which the app shows them.
const allSources = [SourceType.local, SourceType.plex, SourceType.navidrome, SourceType.jellyfin, SourceType.hifi];

extension Sources on Sotto {
  /// Uses the first source that is known, when none is in use. Nothing happens when the app knows none, as at its first start.
  void useKnown() {
    if (source.type != SourceType.none) return;
    for (final type in allSources) {
      if (type == SourceType.local ? folders.isEmpty : known(type) == null) continue;
      return use(type);
    }
  }
}
