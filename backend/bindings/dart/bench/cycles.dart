// Counts the processor cycles that this thread spends outside the kernel. Unlike time, they do not depend on the clock speed. Linux on x86-64 only.
import 'dart:ffi';

import 'package:ffi/ffi.dart';

final _process = DynamicLibrary.process();
final _syscall = _process.lookupFunction<Long Function(Long, Pointer<Uint32>, Int, Int, Int, Long), int Function(int, Pointer<Uint32>, int, int, int, int)>(
  'syscall',
);
final _read = _process.lookupFunction<Long Function(Int, Pointer<Int64>, Size), int Function(int, Pointer<Int64>, int)>('read', isLeaf: true);

final _to = calloc<Int64>();
final int _file = () {
  final a = calloc<Uint32>(32); // perf_event_attr
  a[1] = 112;
  a[3] = 4; // on a processor with two kinds of core only the fast ones count, so pin the program to one: taskset -c 2
  a[10] = 1 << 5 | 1 << 6; // exclude_kernel and exclude_hv
  final file = _syscall(298, a, 0, -1, -1, 0);
  if (file < 0) throw StateError('This system does not let a program count its cycles');
  return file;
}();
int cycles() {
  _read(_file, _to, 8);
  return _to.value;
}

/// Runs each function [times] times, in turns, after [warm] rounds of warm-up. Returns the median, the 99th percentile and the maximum in cycles.
Map<String, (int, int, int)> measure(Map<String, void Function(int i)> all, {int times = 300, int warm = 100}) {
  final found = {for (final name in all.keys) name: <int>[]};
  for (var i = -warm; i < times; i++) {
    all.forEach((name, run) {
      final before = cycles();
      run(i + warm);
      final after = cycles();
      if (i >= 0) found[name]!.add(after - before);
    });
  }
  return found.map((name, t) {
    t.sort();
    return MapEntry(name, (t[t.length ~/ 2], t[t.length * 99 ~/ 100], t.last));
  });
}

void show(Map<String, (int, int, int)> found, {int each = 1}) => found.forEach((name, t) {
  String k(int n) => (n / each / 1000).toStringAsFixed(2).padLeft(10);
  print('${name.padRight(44)}${k(t.$1)}${k(t.$2)}${k(t.$3)}');
});
