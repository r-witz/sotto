import 'dart:async';

import 'package:flutter/widgets.dart';

/// Tells [builder] only after a moment that [waiting] is true, so that a short wait shows nothing at all.
class Late extends StatefulWidget {
  const Late({required this.waiting, required this.builder, super.key});
  final bool waiting;
  final Widget Function(BuildContext context, bool late) builder;
  @override
  State<Late> createState() => _LateState();
}

class _LateState extends State<Late> {
  static const _moment = Duration(milliseconds: 400);
  Timer? _timer;
  bool _late = false;

  @override
  void initState() {
    super.initState();
    _look();
  }

  @override
  void didUpdateWidget(Late old) {
    super.didUpdateWidget(old);
    _look();
  }

  void _look() {
    if (!widget.waiting) {
      _timer?.cancel();
      _timer = null;
      _late = false; // this runs just before a build
    } else if (!_late) {
      _timer ??= Timer(_moment, () => setState(() => _late = true));
    }
  }

  @override
  void dispose() {
    _timer?.cancel();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => widget.builder(context, _late);
}
