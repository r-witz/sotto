import 'package:flutter/widgets.dart';

/// Lets a list fade out at its upper and lower edge.
class FadeEdges extends StatelessWidget {
  const FadeEdges({required this.child, this.top = 26, this.bottom = 44, super.key});
  final Widget child;
  final double top, bottom;

  static const _full = Color(0xff000000), _none = Color(0x00000000);

  @override
  Widget build(BuildContext context) => ShaderMask(
    blendMode: BlendMode.dstIn,
    shaderCallback: (box) => LinearGradient(
      begin: Alignment.topCenter,
      end: Alignment.bottomCenter,
      colors: const [_none, _full, _full, _none],
      stops: [0, top / box.height, 1 - bottom / box.height, 1],
    ).createShader(box),
    child: child,
  );
}
