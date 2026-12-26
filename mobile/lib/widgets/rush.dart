import 'package:flutter/widgets.dart';

/// Says that a list flies past, pulled by its scroll bar. Covers in it then wait until it rests, because nobody would see them.
class Rush extends InheritedWidget {
  const Rush({required this.on, required super.child, super.key});
  final ValueNotifier<bool> on;

  static ValueNotifier<bool>? of(BuildContext context) => context.getInheritedWidgetOfExactType<Rush>()?.on;

  @override
  bool updateShouldNotify(Rush old) => on != old.on;
}
