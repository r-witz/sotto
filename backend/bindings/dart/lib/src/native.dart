// ignore_for_file: camel_case_types, non_constant_identifier_names
/// The functions of native/sotto_dart.h, and helpers to pass text and bytes to and from C.
@DefaultAsset('package:sotto/native.dart')
library;

import 'dart:convert';
import 'dart:ffi';
import 'dart:typed_data';

import 'sotto_h.dart';

final class sotto_dart extends Struct {
  external Pointer<sotto> s;
  @Array(1024)
  external Array<Uint64> room;
}

@Native<Int32 Function(Pointer<sotto_config>, Pointer<Void>, Int64, Pointer<Pointer<sotto_dart>>)>()
external int sotto_dart_open(Pointer<sotto_config> config, Pointer<Void> post, int port, Pointer<Pointer<sotto_dart>> out);
@Native<Void Function(Pointer<sotto_dart>)>()
external void sotto_dart_close(Pointer<sotto_dart> d);
@Native<Void Function(Pointer<Void>)>()
external void sotto_dart_free_picture(Pointer<Void> held);
@Native<Void Function(Pointer<sotto_dart>)>()
external void sotto_dart_show(Pointer<sotto_dart> d);
@Native<Void Function(Int32, Int64)>()
external void sotto_dart_command(int command, int value);

/// The text at [p], or '' when [p] is null.
String textAt(Pointer<Char> p) {
  if (p == nullptr) return '';
  final bytes = p.cast<Uint8>();
  var length = 0, all = 0;
  for (int c; (c = bytes[length]) != 0; length++) {
    all |= c;
  }
  final list = bytes.asTypedList(length);
  return all < 128 ? String.fromCharCodes(list) : utf8.decode(list, allowMalformed: true); // a file path may contain bytes that are not UTF-8
}

extension Texts on Allocator {
  /// [text] as a C string. C would stop reading at a zero character, so a text that contains one is an error.
  Pointer<Char> text(String text) {
    if (text.contains('\x00')) throw ArgumentError.value(text, 'text', 'holds a zero character');
    return bytes(utf8.encode(text)).cast();
  }

  /// A copy of [list], followed by a zero byte.
  Pointer<Uint8> bytes(Uint8List list) {
    final p = this<Uint8>(list.length + 1);
    p.asTypedList(list.length + 1)
      ..setAll(0, list)
      ..[list.length] = 0;
    return p;
  }
}
