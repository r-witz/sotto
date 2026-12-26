import 'package:flutter/semantics.dart';
import 'package:flutter/widgets.dart';

/// A title that a screen reader can jump to: [level] 1 is the name of a page, 2 that of a part of it, and 3 that of a group in such a part.
///
/// The name of a page is also what the reader says when the page opens, and where it begins to read.
class Heading extends StatefulWidget {
  const Heading(this.level, {required this.child, super.key});
  final int level;
  final Widget child;
  @override
  State<Heading> createState() => _HeadingState();
}

class _HeadingState extends State<Heading> {
  @override
  void initState() {
    super.initState();
    if (widget.level == 1) WidgetsBinding.instance.addPostFrameCallback((_) => _begin());
  }

  /// On a page that was opened from another one, the reader would begin with the button that leads back.
  void _begin() {
    if (!mounted || !MediaQuery.accessibleNavigationOf(context)) return;
    final route = ModalRoute.of(context), arriving = route?.animation;
    if (route == null || arriving == null || route.isFirst) return;
    void arrived(AnimationStatus status) {
      if (status != AnimationStatus.completed) return;
      arriving.removeStatusListener(arrived);
      if (mounted && route.isCurrent) context.findRenderObject()?.sendSemanticsEvent(const FocusSemanticEvent());
    }

    arriving.addStatusListener(arrived);
    arrived(arriving.status);
  }

  @override
  Widget build(BuildContext context) => Semantics(header: true, headingLevel: widget.level, namesRoute: widget.level == 1, child: widget.child);
}
