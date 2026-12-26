// Checks with a C compiler that lib/src matches sotto.h, sotto_dart.h and dart_native_api.h: every struct, field, function and enum value, for all
// platforms. The test parses the Dart files themselves, so it does not rely on tool/generate.dart.
@TestOn('linux || mac-os')
library;

import 'dart:io';

import 'package:sotto/sotto.dart';
import 'package:test/test.dart';

const cTypes = {
  'Uint8': 'uint8_t', 'Int32': 'int32_t', 'Uint32': 'uint32_t', 'Int64': 'int64_t', 'Uint64': 'uint64_t', 'Size': 'size_t', //
  'Float': 'float', 'Double': 'double', 'Char': 'char', 'Void': 'void',
};

/// The C type of a Dart native type. Dart has no const, so it is left out.
String c(String type) {
  final pointer = RegExp(r'^Pointer<(.*)>$').firstMatch(type);
  return pointer == null ? cTypes[type] ?? type : '${c(pointer[1]!)} *';
}

String snake(String name) => name.replaceAllMapped(RegExp('[A-Z]'), (m) => '_${m[0]}').toUpperCase();

void main() {
  final lines = <String>[], functions = <String>{}, structs = <String>{};
  for (final path in ['lib/src/sotto_h.dart', 'lib/src/native.dart']) {
    final text = File(path).readAsStringSync();
    for (final m in RegExp(r'final class (\w+) extends Struct \{(.*?)\n\}', dotAll: true).allMatches(text)) {
      final name = m[1]!, copy = <String>[];
      structs.add(name);
      for (final f in RegExp(r'(?:@(\w+)\(([^)]*)\)\s+)?external ([\w<>]+) (\w+);').allMatches(m[2]!)) {
        final array = f[1] == 'Array', type = array ? RegExp(r'^Array<(.*)>$').firstMatch(f[3]!)![1]! : f[1] ?? f[3]!;
        copy.add('${c(type)} ${f[4]}${array ? '[${f[2]}]' : ''};');
        lines.add('SAME_FIELD($name, ${f[4]})');
      }
      // A copy of the struct as Dart sees it. Dart lays out the fields in order, by the rules of C.
      lines.insert(0, 'typedef struct dart_$name { ${copy.join(' ')} } dart_$name;');
      lines.add('IS(sizeof(dart_$name), sizeof($name));');
      lines.add('_Static_assert(${copy.length} == FIELDS_$name, "$name has as many fields");');
    }
    for (final m in RegExp(r'@Native<([\w<>]+)\s+Function\(([^)]*)\)>\(\)\s*external \S+ (\w+)\(').allMatches(text)) {
      functions.add(m[3]!);
      final takes = _split(m[2]!).map(c);
      lines.add('IS_FUNCTION(${m[3]}, ${c(m[1]!)}, ${takes.isEmpty ? 'void' : takes.join(', ')})');
    }
  }
  final enums = <String, (String, List<Enum>)>{
    'sotto_kind': ('SOTTO_', Kind.values),
    'sotto_event_type': ('SOTTO_EVENT_', EventType.values),
    'sotto_source_type': ('SOTTO_SOURCE_', SourceType.values),
    'sotto_sort': ('SOTTO_SORT_', Sort.values),
    'sotto_filter': ('SOTTO_FILTER_', Filter.values),
    'sotto_section': ('SOTTO_HOME_', Section.values),
    'sotto_codec': ('SOTTO_CODEC_', Codec.values),
    'sotto_repeat': ('SOTTO_REPEAT_', Repeat.values),
    'sotto_dsd': ('SOTTO_DSD_', Dsd.values),
    'sotto_output_type': ('SOTTO_OUTPUT_', OutputType.values),
  };
  for (final (prefix, values) in enums.values) {
    lines.addAll([for (final v in values) 'IS($prefix${snake(v.name)}, ${v.index});']);
  }
  lines.addAll([for (final v in Problem.values) 'IS(SOTTO_${snake(v.name)}, ${-v.index});']);
  lines.addAll([for (final v in PathStep.values) 'IS(SOTTO_PATH_${snake(v.name)}, 1 << ${v.index});']);
  lines.addAll(['IS(SOTTO_LIKED, ${Item.liked.id});', 'IS(SOTTO_MOST_PINS, ${Sotto.mostPins});', 'IS(SOTTO_BACKDROP_SIDE, ${Look.side});']);
  lines.addAll(['IS(SOTTO_ANY, 0xffffffffu);', 'IS(SOTTO_EQ_BANDS, 10);', 'IS(SOTTO_READY, 1);', 'IS(SOTTO_WAIT, 0);']);

  final header = File('../../include/sotto.h').readAsStringSync().replaceAll(RegExp(r'//[^\n]*|/\*.*?\*/', dotAll: true), '');
  final own = File('native/sotto_dart.h').readAsStringSync();

  test('nothing of the headers is missing', () {
    Set<String> found(String pattern, String text) => {for (final m in RegExp(pattern, multiLine: true).allMatches(text)) m[1]!};
    expect(functions, found(r'^SOTTO_API [^(]*?(\w+)\(', header + own));
    expect(structs, {...found(r'^typedef struct (\w+) \{', header), 'sotto_dart'});
    for (final m in RegExp(r'typedef enum (\w+) \{([^}]*)\}').allMatches(header)) {
      final count = m[2]!.split(',').where((v) => v.trim().isNotEmpty).length;
      // SOTTO_HOME_SECTIONS is the number of sections, and Dart has no enum for sotto_answer.
      if (m[1] == 'sotto_section') {
        expect(count, Section.values.length + 1);
      } else if (m[1] == 'sotto_problem') {
        expect(count, Problem.values.length);
      } else if (m[1] != 'sotto_answer') {
        expect(count, enums[m[1]]!.$2.length, reason: m[1]);
      }
    }
    expect(found(r'(SOTTO_PATH_\w+) =', header).length, PathStep.values.length);
  });

  final folder = Directory.systemTemp.createTempSync('sotto_layout');
  tearDownAll(() => folder.deleteSync(recursive: true));
  final counts = [
    for (final m in RegExp(r'^typedef struct (\w+) \{(.*?)\} \1;', multiLine: true, dotAll: true).allMatches(header))
      '#define FIELDS_${m[1]} ${m[2]!.replaceAll(RegExp(r'\([^()]*\)(?=;)'), '').split(RegExp('[;,]')).where((f) => f.trim().isNotEmpty).length}',
  ];
  final source = File('${folder.path}/layout.c')
    ..writeAsStringSync('''
#include "sotto_dart.h"
#include <stddef.h>
#define FIELDS_sotto_dart 2
${counts.join('\n')}
struct sotto_dart { sotto *s; uint64_t room[1024]; }; // the beginning of the one in sotto_dart.c, which is private
#define IS(a, b) _Static_assert((long long)(a) == (long long)(b), #a " is " #b)
#define SIZE(type, field) sizeof(((type *)0)->field)
// The same place, size and kind: a number with a sign, without one, a fraction, or a pointer or struct.
#define KIND(type, field) _Generic(((type *)0)->field, int8_t: 1, int32_t: 1, int64_t: 1, uint8_t: 2, uint32_t: 2, uint64_t: 2, float: 3, double: 3, default: 4)
#define SAME_FIELD(type, field) IS(offsetof(dart_##type, field), offsetof(type, field)); IS(SIZE(dart_##type, field), SIZE(type, field)); IS(KIND(dart_##type, field), KIND(type, field));
#define IS_FUNCTION(name, gives, ...) _Static_assert(__builtin_types_compatible_p(__typeof__(name), gives(__VA_ARGS__)), #name);
${lines.join('\n')}
''');

  // const makes types different for the compiler, but not for the machine code.
  String loose(String text) => text.replaceAll(RegExp(r'\bconst\b'), '');
  for (final h in ['../../include/sotto.h', 'native/sotto_dart.h']) {
    File('${folder.path}/${h.split('/').last}').writeAsStringSync(loose(File(h).readAsStringSync()));
  }
  ProcessResult compile(List<String> arguments) =>
      Process.runSync('clang', [...arguments, '-std=gnu11', '-ffreestanding', '-Wno-everything', '-fsyntax-only', '-I', folder.path]);

  for (final target in ['x86_64-linux-gnu', 'aarch64-linux-android', 'armv7a-linux-androideabi', 'arm64-apple-ios', 'x86_64-pc-windows-msvc']) {
    test('layout for $target', () {
      final done = compile(['--target=$target', source.path]);
      expect(done.exitCode, 0, reason: '${done.stderr}');
    });
  }

  test('a wrong field, function or value is found', () {
    final good = source.readAsStringSync();
    for (final (from, to) in [
      ('uint32_t length; uint32_t disc;', 'uint32_t disc; uint32_t length;'),
      ('double at; float volume;', 'double at; int32_t volume;'),
      ('int64_t added;', 'uint64_t added;'),
      ('IS_FUNCTION(sotto_seek, void, sotto *, uint32_t)', 'IS_FUNCTION(sotto_seek, void, sotto *, int32_t)'),
      ('IS(SOTTO_SORT_NAME, 2);', 'IS(SOTTO_SORT_NAME, 3);'),
    ]) {
      expect(good, contains(from));
      final bad = File('${folder.path}/bad.c')..writeAsStringSync(good.replaceFirst(from, to));
      expect(compile([bad.path]).exitCode, isNot(0), reason: to);
    }
  });

  test('the messages to a port are those of the Dart SDK', () {
    final sdk = '${File(Platform.resolvedExecutable).parent.parent.path}/include';
    final include = Directory(sdk).existsSync() ? sdk : '${Platform.environment['FLUTTER_ROOT']}/bin/cache/dart-sdk/include';
    File('${folder.path}/message.c').writeAsStringSync('''
#include "dart_native_api.h"
#include "${File('native/sotto_dart.c').absolute.path}"
#define IS(a, b) _Static_assert((a) == (b), #a)
#define FIELD(a, b) IS(offsetof(message, as.a) , offsetof(Dart_CObject, value.b)); IS(sizeof(((message *)0)->as.a), sizeof(((Dart_CObject *)0)->value.b))
IS(MESSAGE_NULL, Dart_CObject_kNull); IS(MESSAGE_INT64, Dart_CObject_kInt64); IS(MESSAGE_ARRAY, Dart_CObject_kArray); IS(MESSAGE_BYTES, Dart_CObject_kTypedData);
IS(BYTES_UINT8, Dart_TypedData_kUint8); IS(sizeof(Dart_Port), sizeof(int64_t));
FIELD(number, as_int64); FIELD(array.count, as_array.length); FIELD(array.at, as_array.values);
FIELD(bytes.type, as_typed_data.type); FIELD(bytes.size, as_typed_data.length); FIELD(bytes.at, as_typed_data.values);
_Static_assert(sizeof(message) >= sizeof(Dart_CObject), "room for all of it");
''');
    final done = Process.runSync('clang', ['-std=gnu11', '-fsyntax-only', '-I', include, '-I', '../../include', '-I', 'native', '${folder.path}/message.c']);
    expect(done.exitCode, 0, reason: '${done.stderr}');
  });
}

/// Splits the arguments of a function type at the commas that are not inside <>.
List<String> _split(String text) {
  final out = <String>[];
  var depth = 0, from = 0;
  for (var i = 0; i <= text.length; i++) {
    if (i == text.length || (text[i] == ',' && depth == 0)) {
      if (text.substring(from, i).trim().isNotEmpty) out.add(text.substring(from, i).trim());
      from = i + 1;
    } else {
      depth += text[i] == '<' ? 1 : (text[i] == '>' ? -1 : 0);
    }
  }
  return out;
}
