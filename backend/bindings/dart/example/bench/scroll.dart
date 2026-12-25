// Measures what the user feels: the time from the start to the first list, and the frames while scrolling through all covers.
//   flutter run --profile -t bench/scroll.dart
// It prints its results and ends. Milliseconds are only reliable on an idle machine, so the work of a frame is also counted in cycles where the system
// allows it.
import 'dart:io';

import 'package:example/main.dart';
import 'package:flutter/material.dart';
import 'package:flutter/scheduler.dart';

import '../../bench/cycles.dart';

/// Counts the cycles that the UI thread spends on each frame.
final class _Counting extends WidgetsFlutterBinding {
  final work = <int>[];
  bool _can = true;
  int _start = 0;

  @override
  void handleBeginFrame(Duration? rawTimeStamp) {
    try {
      if (_can) _start = cycles();
    } on Object {
      _can = false;
    }
    super.handleBeginFrame(rawTimeStamp);
  }

  @override
  void handleDrawFrame() {
    super.handleDrawFrame();
    if (_can) work.add(cycles() - _start);
  }
}

String _memory() => File('/proc/self/status').readAsLinesSync().where((l) => l.startsWith('VmHWM') || l.startsWith('RssAnon')).join(' ');

Future<void> main() async {
  final watch = Stopwatch()..start();
  final binding = _Counting();
  final s = await openSotto(), opened = watch.elapsedMilliseconds, scroll = ScrollController();
  runApp(
    MaterialApp(
      theme: ThemeData.dark(),
      home: Home(s, scroll: scroll),
    ),
  );
  await WidgetsBinding.instance.endOfFrame;
  final n = s.albums().length;
  debugPrint('BENCH main to open $opened ms, to the first list of $n albums ${watch.elapsedMilliseconds} ms');
  await Future<void>.delayed(const Duration(seconds: 2));
  while (s.scanState.running) {
    await Future<void>.delayed(const Duration(milliseconds: 100));
  }
  debugPrint('BENCH nothing left to scan after ${watch.elapsedMilliseconds} ms');

  final frames = <FrameTiming>[];
  SchedulerBinding.instance.addTimingsCallback(frames.addAll);
  for (final (name, rows) in [('a finger, 20 rows a second', 200), ('a fling, 300 rows a second', 3000), ('all covers in 20 seconds', n)]) {
    scroll.jumpTo(0);
    await Future<void>.delayed(const Duration(seconds: 1));
    frames.clear();
    binding.work.clear();
    final to = (rows * 64.0).clamp(0.0, scroll.position.maxScrollExtent);
    await scroll.animateTo(
      to,
      duration: Duration(seconds: rows == n ? 20 : 10),
      curve: Curves.linear,
    );
    await Future<void>.delayed(const Duration(milliseconds: 1100)); // Flutter reports the timings once a second
    String of(Iterable<num> values) {
      final t = [...values]..sort();
      return t.isEmpty ? '-' : [t[t.length ~/ 2], t[t.length * 99 ~/ 100], t.last].map((v) => v.toStringAsFixed(1)).join(' / ');
    }

    final build = of(frames.map((f) => f.buildDuration.inMicroseconds / 1000)), draw = of(frames.map((f) => f.rasterDuration.inMicroseconds / 1000));
    debugPrint(
      'BENCH $name: ${frames.length} frames; middle / 99 of 100 / most: build $build ms, ${of(binding.work.map((c) => c / 1e6))} M cycles; draw $draw ms',
    );
  }
  debugPrint('BENCH memory ${_memory()}');
  s.close();
  exit(0);
}
