import 'dart:math' as math;

import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../design/styles.dart';
import '../music/music.dart';
import '../shared/texts.dart';
import '../widgets/press.dart';
import '../widgets/words.dart';
import 'section.dart';

/// How the app looks.
class LookPart extends StatelessWidget {
  const LookPart({super.key});
  static const _themes = {'light': Texts.settingsThemeLight, 'dark': Texts.settingsThemeDark, '': Texts.settingsThemeSystem};

  @override
  Widget build(BuildContext context) => SettingsSection(
    title: Texts.settingsTheme,
    gap: 0,
    child: ValueListenableBuilder(
      valueListenable: Music.of(context).theme,
      builder: (context, chosen, _) => Row(
        crossAxisAlignment: CrossAxisAlignment.start,
        spacing: 10,
        children: [
          for (final MapEntry(key: theme, value: name) in _themes.entries)
            Expanded(
              child: _Theme(theme: theme, name: name, chosen: theme == chosen),
            ),
        ],
      ),
    ),
  );
}

class _Theme extends StatelessWidget {
  const _Theme({required this.theme, required this.name, required this.chosen});
  final String theme, name;
  final bool chosen;

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Press(
      onTap: () => Music.of(context).setTheme(theme),
      label: name,
      selected: chosen,
      radius: BorderRadius.circular(sizes.themeRadius),
      child: Column(
        children: [
          AspectRatio(
            aspectRatio: sizes.themeRatio,
            child: CustomPaint(
              painter: _ThemePainter(theme: theme, accent: context.accent.fill, edge: palette.edge, page: palette.page, chosen: chosen),
            ),
          ),
          const SizedBox(height: 11),
          Words(name, types.themeName, color: chosen ? palette.text : palette.text2, align: TextAlign.center),
        ],
      ),
    );
  }
}

/// The app in small, in one theme or half in each.
class _ThemePainter extends CustomPainter {
  const _ThemePainter({required this.theme, required this.accent, required this.edge, required this.page, required this.chosen});
  final String theme;
  final Color accent, edge, page;
  final bool chosen;

  @override
  void paint(Canvas canvas, Size size) {
    final box = RRect.fromRectAndRadius(Offset.zero & size, Radius.circular(sizes.themeRadius));
    if (chosen) {
      canvas
        ..drawDRRect(box.inflate(6), box.inflate(3), Paint()..color = accent)
        ..drawDRRect(box.inflate(3), box, Paint()..color = page);
    } else {
      canvas.drawDRRect(box.inflate(1), box, Paint()..color = edge);
    }
    canvas
      ..save()
      ..clipRRect(box);
    _app(canvas, size, dark: theme == 'dark');
    if (theme.isEmpty) {
      canvas.clipPath(
        Path()
          ..moveTo(size.width, 0)
          ..lineTo(size.width, size.height)
          ..lineTo(0, size.height)
          ..close(),
      );
      _app(canvas, size, dark: true);
    }
    canvas.restore();
  }

  void _app(Canvas canvas, Size size, {required bool dark}) {
    final back = dark ? const Color(0xff0b0b0d) : const Color(0xfffbfbfc), thing = dark ? const Color(0x2bffffff) : const Color(0x210c0c0e);
    // The light of a cover falls in from the top, at 160 degrees as in CSS.
    const angle = 160 * math.pi / 180;
    final way = Offset(math.sin(angle), -math.cos(angle)), middle = size.center(Offset.zero);
    final reach = (size.width * way.dx.abs() + size.height * way.dy.abs()) / 2;
    canvas.drawRect(
      Offset.zero & size,
      Paint()
        ..shader = LinearGradient(
          colors: [Color.lerp(dark ? back : const Color(0xffffffff), accent, dark ? .34 : .26)!, back],
          stops: const [0, .7],
          begin: Alignment((middle - way * reach).dx / size.width * 2 - 1, (middle - way * reach).dy / size.height * 2 - 1),
          end: Alignment((middle + way * reach).dx / size.width * 2 - 1, (middle + way * reach).dy / size.height * 2 - 1),
        ).createShader(Offset.zero & size),
    );
    final w = size.width, paint = Paint()..color = thing;
    // Lines of text at the left.
    final left = w * .08, top = size.height * .15, high = size.height * .34;
    for (final (i, part) in const [1.0, .8, .9].indexed) {
      canvas.drawRRect(RRect.fromLTRBR(left, top + high * .42 * i, left + w * .15 * part, top + high * (.42 * i + .16), const Radius.circular(2)), paint);
    }
    // Three covers, and the small player below.
    final from = w * .32, gap = w * .042, side = (w * .6 - 2 * gap) / 3;
    for (var i = 0; i < 3; i++) {
      canvas.drawRRect(RRect.fromRectAndRadius(Rect.fromLTWH(from + i * (side + gap), w * .13, side, side), Radius.circular(side * .24)), paint);
    }
    final bar = RRect.fromLTRBR(from, size.height * .7, w * .92, size.height * .89, const Radius.circular(9));
    canvas
      ..drawRRect(
        bar.shift(const Offset(0, 2)),
        Paint()
          ..color = const Color(0x24000000)
          ..maskFilter = const MaskFilter.blur(BlurStyle.normal, 4),
      )
      ..drawRRect(bar, Paint()..color = dark ? const Color(0xff29292e) : const Color(0xffffffff))
      ..drawRRect(
        RRect.fromRectAndRadius(Rect.fromLTWH(bar.left + bar.width * .06, bar.top - 1, bar.width * .42, 3), const Radius.circular(2)),
        // Without a cover the accent is nearly black or white, whichever the theme of the app does not have as its page.
        Paint()..color = HSVColor.fromColor(accent).saturation < .2 ? Color(dark ? 0xffffffff : 0xff0a0a0c) : accent,
      );
  }

  @override
  bool shouldRepaint(_ThemePainter old) => theme != old.theme || accent != old.accent || edge != old.edge || page != old.page || chosen != old.chosen;
}
