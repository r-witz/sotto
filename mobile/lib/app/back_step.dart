import 'package:flutter/widgets.dart';

import 'nav.dart';
import 'page_route.dart';

/// Something within a page that Back closes before it leaves the page, such as a search field that is open or a page that is being edited.
class BackStep extends StatefulWidget {
  const BackStep({required this.open, required this.onBack, required this.child, this.ends = false, super.key});
  final bool open;
  final VoidCallback onBack;

  /// Whether it is also closed when the user goes to another tab.
  final bool ends;
  final Widget child;
  @override
  State<BackStep> createState() => _BackStepState();
}

class _BackStepState extends State<BackStep> {
  PlaceRoute? _route;
  late Nav _nav;

  late final Step _step = (close: () => widget.onBack(), ends: widget.ends);

  void _tell() {
    final steps = _route?.steps;
    if (steps == null || steps.contains(_step) == widget.open) return;
    widget.open ? steps.add(_step) : steps.remove(_step);
    _nav.stepsChanged();
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _nav = Nav.of(context);
    _route ??= PlaceRoute.of(context);
    _tell();
  }

  @override
  void didUpdateWidget(BackStep old) {
    super.didUpdateWidget(old);
    _tell();
  }

  @override
  void dispose() {
    if (_route?.steps.remove(_step) ?? false) _nav.stepsChanged();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => widget.child;
}
