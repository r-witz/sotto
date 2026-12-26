// Generates lib/src/sotto_h.dart from include/sotto.h: every struct and function, under its C name.
//   dart run tool/generate.dart
// test/layout_test.dart checks the result against the header with a C compiler.
import 'dart:io';

const basic = {
  'uint8_t': ('Uint8', 'int'),
  'int32_t': ('Int32', 'int'),
  'uint32_t': ('Uint32', 'int'),
  'sotto_id': ('Uint32', 'int'),
  'int64_t': ('Int64', 'int'),
  'uint64_t': ('Uint64', 'int'),
  'size_t': ('Size', 'int'),
  'float': ('Float', 'double'),
  'double': ('Double', 'double'),
  'char': ('Char', 'int'),
  'void': ('Void', 'void'),
};
final numbers = <String, int>{};

String withoutConst(String c) => c.replaceAll(RegExp(r'\bconst\b'), ' ').trim();

/// The native type and the Dart type for a C type such as "uint32_t *".
(String, String) typeOf(String c) {
  final name = RegExp(r'\w+').firstMatch(c)![0]!, stars = '*'.allMatches(c).length;
  if (stars == 0) return basic[name] ?? (name, name);
  final to = basic[name]?.$1 ?? name;
  final pointer = '${'Pointer<' * stars}$to${'>' * stars}';
  return (pointer, pointer);
}

/// The value of an array length such as "SIDE * SIDE * 4", whose factors are numbers or names of constants.
int size(String c) => c.split('*').map((e) => e.trim()).map((e) => numbers[e] ?? int.parse(e)).reduce((a, b) => a * b);

Iterable<String> fields(String body) sync* {
  for (final field in body.split(';').map((f) => withoutConst(f)).where((f) => f.isNotEmpty)) {
    final function = RegExp(r'\(\*(\w+)\)').firstMatch(field);
    if (function != null) {
      yield '  external Pointer<Void> ${function[1]};';
      continue;
    }
    final base = RegExp(r'^\w+').firstMatch(field)![0]!;
    for (final one in field.substring(base.length).split(',')) {
      final parts = RegExp(r'^([\s*]*)(\w+)\s*(?:\[(.*)\])?$').firstMatch(one.trim())!;
      final (native, dart) = typeOf('$base${parts[1]}');
      final name = parts[2], count = parts[3];
      if (count != null) {
        yield '  @Array(${size(count)})\n  external Array<$native> $name;';
      } else {
        yield '${native == dart ? '' : '  @$native()\n'}  external $dart $name;';
      }
    }
  }
}

void main() {
  final here = Platform.script.resolve('.');
  final text = File.fromUri(here.resolve('../../../include/sotto.h')).readAsStringSync().replaceAll(RegExp(r'//[^\n]*|/\*.*?\*/', dotAll: true), '');
  for (final m in RegExp(r'^#define (SOTTO_\w+)[ \t]+(\d+)u?\s*$', multiLine: true).allMatches(text)) {
    numbers[m[1]!] = int.parse(m[2]!);
  }
  final out = StringBuffer('''
// Made from include/sotto.h by tool/generate.dart. The names are those of C.
// No call is a leaf: some call the host on the same thread, which posts to the isolate.
// ignore_for_file: camel_case_types, constant_identifier_names, non_constant_identifier_names
@DefaultAsset('package:sotto/sotto.dart')
library;

import 'dart:ffi';

const SOTTO_LAYOUT = ${numbers['SOTTO_LAYOUT']};

final class sotto extends Opaque {}
''');
  for (final m in RegExp(r'^typedef struct (\w+) \{(.*?)\} \1;', multiLine: true, dotAll: true).allMatches(text)) {
    out.write('\nfinal class ${m[1]} extends Struct {\n${fields(m[2]!).join('\n')}\n}\n');
  }
  out.writeln();
  for (final m in RegExp(r'^SOTTO_API ([^;(]+?)(\w+)\(([^;]*?)\);', multiLine: true).allMatches(text)) {
    final (native, dart) = typeOf(withoutConst(m[1]!));
    final takes = <(String, String, String)>[];
    if (m[3]!.trim() != 'void') {
      for (final one in m[3]!.split(',').map(withoutConst)) {
        final parts = RegExp(r'^(.*?)(\w+)\s*(\[.*\])?$', dotAll: true).firstMatch(one)!;
        final (n, d) = typeOf(parts[1]! + (parts[3] == null ? '' : '*'));
        takes.add((n, d, parts[2]!));
      }
    }
    out.writeln('@Native<$native Function(${takes.map((t) => t.$1).join(', ')})>()');
    out.writeln('external $dart ${m[2]}(${takes.map((t) => '${t.$2} ${t.$3}').join(', ')});');
  }
  final file = File.fromUri(here.resolve('../lib/src/sotto_h.dart'));
  file.writeAsStringSync(out.toString());
  final done = Process.runSync(Platform.resolvedExecutable, ['format', '--page-width=140', file.path]);
  if (done.exitCode != 0) throw done.stderr;
}
