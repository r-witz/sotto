// A large queue is shuffled in the background. This checks what sotto.h promises about it at sotto_get_queue, with 20,000 tracks.
import 'dart:io';

import 'package:sotto/sotto.dart';
import 'package:test/test.dart';

import 'world.dart';

void main() {
  test('a mixed queue of 20,000 tracks may be short at first, never changes what it said, and is whole after its event', () async {
    final folder = Directory.systemTemp.createTempSync('sotto_queue');
    addTearDown(() => folder.deleteSync(recursive: true));
    makeMusic('${folder.path}/music', albums: 40, tracks: 500, seconds: 0.01);
    final s = await openLibrary('${folder.path}/data', '${folder.path}/music');
    addTearDown(s.close);
    final all = s.tracks();
    expect(all.length, 20000);
    final ids = all.ids.toSet();

    var short = 0;
    for (var round = 0; round < 20; round++) {
      s.play(Item.everything, start: null, shuffle: true);
      s.setPlaying(false);
      final first = s.queue;
      expect(first.tracks.length, first.entries.length);
      expect(first.current, lessThan(first.tracks.length));
      expect(first.tracks[first.current].id, s.player.track);
      if (first.tracks.length < 20000) {
        short++;
        expect(first.tracks.length, greaterThan(64)); // counted from the first track: they last only 10 ms, so the player may have moved on
        await until(s, () => s.queue.tracks.length == 20000);
      }
      final whole = s.queue; // compared by hand, because expect() takes minutes for sets of this size
      var same = 0;
      while (same < first.entries.length && whole.tracks.ids[same] == first.tracks.ids[same] && whole.entries[same] == first.entries[same]) {
        same++;
      }
      expect(same, first.entries.length);
      expect(ids.difference(whole.tracks.ids.toSet()), isEmpty);
      expect(whole.entries.toSet().length, 20000);
    }
    printOnFailure('$short of 20 were short at first');

    // A change made right after the shuffle waits until the queue is complete, and is not lost.
    s.play(Item.everything, shuffle: true);
    s.setPlaying(false);
    final early = s.queue, entry = early.entries[early.current + 5];
    expect(s.queueRemove(entry), isNonZero);
    await until(s, () => s.queue.tracks.length == 19999);
    expect(s.queue.entries.contains(entry), false);
  }, timeout: const Timeout(Duration(minutes: 3)));
}
