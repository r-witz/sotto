import 'package:flutter/widgets.dart';

/// Makes a grid, a list or a row of choices one stop for the Tab key. The arrow keys move inside it.
///
/// Without it, Tab would have to pass every album before it reaches the small player.
class OneStop extends StatefulWidget {
  const OneStop({required this.child, this.rows = false, this.first = 0, this.on = true, super.key});
  final Widget child;

  /// Whether these are rows with buttons. Tab then also reaches the buttons of the row it is in.
  final bool rows;

  /// What Tab goes to when it comes for the first time: the choice that is made.
  final int first;

  /// false: Tab goes to everything, because the arrow keys do something else for now.
  final bool on;

  /// Whether the arrows to the left and to the right move the focus here.
  static bool usesArrows(FocusNode node) => switch (FocusTraversalGroup.maybeOfNode(node)) {
    _Order(:final of) => of.widget.on && !of.widget.rows,
    _ => false,
  };

  @override
  State<OneStop> createState() => _OneStopState();
}

class _OneStopState extends State<OneStop> {
  late final _order = _Order(this);

  /// Where the focus was before it left.
  FocusNode? _last;

  Iterable<FocusNode> _stops(List<FocusNode> all, FocusNode current) {
    if (!widget.on || all.isEmpty) return all;
    if (all.contains(current)) _last = current;
    final last = _last, first = widget.first, at = last != null && all.contains(last) ? last : all[first < all.length ? first : 0];
    if (!widget.rows) return [at];
    final middle = at.rect.center.dy;
    return all.where((node) => node.rect.top <= middle && node.rect.bottom >= middle);
  }

  @override
  Widget build(BuildContext context) => FocusTraversalGroup(policy: _order, child: widget.child);
}

/// Offers only one of all that can have the focus, or one row of them.
class _Order extends ReadingOrderTraversalPolicy {
  _Order(this.of);
  final _OneStopState of;

  @override
  Iterable<FocusNode> sortDescendants(Iterable<FocusNode> descendants, FocusNode currentNode) =>
      of._stops(super.sortDescendants(descendants, currentNode).toList(), currentNode);
}
