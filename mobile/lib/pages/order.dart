import 'package:flutter/foundation.dart';
import 'package:sotto/sotto.dart';

import '../shared/texts.dart';

/// How a list is sorted, and what of it is shown. Every list of the library keeps its own.
@immutable
final class Order {
  const Order(this.sort, this.filter);
  final Sort sort;
  final Filter filter;

  /// The orders that a list offers. The first one is what it has until the user chooses.
  static const albums = {
    Sort.added: Texts.librarySortAdded,
    Sort.name: Texts.librarySortTitle,
    Sort.artist: Texts.librarySortArtist,
    Sort.year: Texts.librarySortYear,
  };
  static const artists = {Sort.name: Texts.librarySortName, Sort.added: Texts.librarySortAdded, Sort.count: Texts.librarySortMostAlbums};

  /// What can be shown alone. Only with a server there is a difference between what is on this device and what is not.
  static Map<Filter, String> filters(Sotto sotto) => {
    Filter.none: Texts.libraryFilterNone,
    if (sotto.source.canDownload) Filter.here: Texts.libraryFilterHere,
    Filter.hires: Texts.libraryFilterHighResolution,
  };

  /// What was chosen before for the list called [name].
  factory Order.read(Sotto sotto, String name, Map<Sort, String> sorts) {
    final sort = sotto.note('library.$name.sort'), filter = sotto.note('library.$name.filter');
    return Order(
      sorts.keys.where((s) => s.name == sort).firstOrNull ?? sorts.keys.first,
      filters(sotto).keys.where((f) => f.name == filter).firstOrNull ?? Filter.none,
    );
  }

  void write(Sotto sotto, String name) => sotto
    ..setNote('library.$name.sort', sort.name)
    ..setNote('library.$name.filter', filter.name);

  @override
  bool operator ==(Object other) => other is Order && other.sort == sort && other.filter == filter;
  @override
  int get hashCode => Object.hash(sort, filter);
}

const _months = [
  Texts.monthJanuary,
  Texts.monthFebruary,
  Texts.monthMarch,
  Texts.monthApril,
  Texts.monthMay,
  Texts.monthJune,
  Texts.monthJuly,
  Texts.monthAugust,
  Texts.monthSeptember,
  Texts.monthOctober,
  Texts.monthNovember,
  Texts.monthDecember,
];

/// The names of the places in a sorted list, and where its letters begin.
({String Function(int index) nameOf, Map<String, int> letters}) placesOf(Sotto sotto, Rows<Item> rows, Sort sort) {
  final marks = sotto.marks(rows, sort), letters = sort == Sort.name || sort == Sort.artist;
  String nameOf(int index) {
    // The mark is that of the year, and a month says more.
    if (sort == Sort.added && index < rows.length) {
      if (rows[index] case Album(:final added)) return Texts.monthInYear(_months[added.month - 1], '${added.year}');
    }
    var low = 0, high = marks.length;
    while (low < high) {
      final middle = (low + high) ~/ 2;
      marks[middle].index <= index ? low = middle + 1 : high = middle;
    }
    if (low == 0) return '';
    final value = marks[low - 1].value;
    if (value == 0) return '•';
    return switch (sort) {
      Sort.name || Sort.artist => String.fromCharCode(value),
      Sort.count => Texts.countAlbums(value),
      _ => '$value',
    };
  }

  return (
    nameOf: nameOf,
    letters: {
      if (letters)
        for (final mark in marks.reversed)
          if (mark.value != 0) String.fromCharCode(mark.value): mark.index,
    },
  );
}
