import 'package:flutter/widgets.dart';

/// A title that a screen reader can jump to: [level] 1 is the name of a page, 2 that of a part of it, and 3 that of a group in such a part.
///
/// The name of a page is also what the reader says when the page opens.
class Heading extends StatelessWidget {
  const Heading(this.level, {required this.child, super.key});
  final int level;
  final Widget child;

  @override
  Widget build(BuildContext context) => Semantics(header: true, headingLevel: level, namesRoute: level == 1, child: child);
}
