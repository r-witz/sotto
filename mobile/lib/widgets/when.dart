import 'package:flutter/widgets.dart';

/// Builds again only when the answer of [test] changes, not every time [watch] tells of a change.
class When extends StatefulWidget {
  const When({required this.watch, required this.test, required this.builder, super.key});
  final Listenable watch;
  final bool Function() test;
  final Widget Function(BuildContext context, bool yes) builder;
  @override
  State<When> createState() => _WhenState();
}

class _WhenState extends State<When> {
  late bool _yes = widget.test();

  void _look() {
    final now = widget.test();
    if (now != _yes) setState(() => _yes = now);
  }

  @override
  void initState() {
    super.initState();
    widget.watch.addListener(_look);
  }

  @override
  void didUpdateWidget(When old) {
    super.didUpdateWidget(old);
    if (old.watch != widget.watch) {
      old.watch.removeListener(_look);
      widget.watch.addListener(_look);
    }
    _yes = widget.test();
  }

  @override
  void dispose() {
    widget.watch.removeListener(_look);
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => widget.builder(context, _yes);
}
