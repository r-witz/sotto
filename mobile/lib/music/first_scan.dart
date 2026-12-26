import 'package:flutter/foundation.dart';
import 'package:sotto/sotto.dart';

/// What the library can show.
enum Stock {
  /// Albums, and maybe more every moment.
  music,

  /// The first scan has not found enough yet to fill a page.
  looking,

  /// There is no music.
  none,
}

/// Watches the first scan of a source. Later ones are silent.
final class FirstScan extends ValueNotifier<Stock> {
  FirstScan(this._sotto) : super(Stock.music) {
    startAgain();
  }

  final Sotto _sotto;

  /// With so many albums a page looks like a page.
  static const _enough = 12;

  /// Whether the first scan still runs. Pages do not change then, because albums would move away from below the finger.
  bool get running => _running;
  bool _running = false;

  /// Call this when another source is in use.
  void startAgain() {
    _running = false;
    look();
  }

  /// Asks the library again. Call this when it says that the scan or the lists have changed.
  void look() {
    final empty = _sotto.tracks().isEmpty;
    if (!_sotto.scanState.running) {
      _running = false;
      value = empty ? Stock.none : Stock.music;
    } else if (empty) {
      _running = true;
      value = Stock.looking;
    } else if (value != Stock.looking || _sotto.albums().length >= _enough) {
      value = Stock.music;
    }
  }
}
