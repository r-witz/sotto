import 'dart:ui' as ui;

import 'package:flutter/widgets.dart';

import '../design/palette.dart';
import '../shared/tokens.dart' show Fades;

ui.Image? _grain;

/// Reads the grain that lies over every backdrop. Call it before the first one is drawn.
Future<void> loadGrain() async {
  if (_grain != null) return;
  final file = await ui.ImmutableBuffer.fromAsset('assets/shared/grain.png');
  final codec = await ui.instantiateImageCodecFromBuffer(file);
  _grain = (await codec.getNextFrame()).image;
  codec.dispose();
}

/// How the cover shines behind a page.
enum BackdropKind {
  /// The page of an album or artist: full light at the top.
  page,

  /// Lists and everything else: the same light, weaker.
  library,

  /// The full player: light on the whole screen, darker at the edges.
  player,
}

/// Draws everything that lies behind a page into one picture: the blurred cover, its fade and the grain.
///
/// Drawing these for every frame would cost far more than the rest of the page. One pixel for each point is enough, because the cover is blurred and
/// the grain is made for that size.
ui.Image bakeBackdrop({required ui.Image light, required double opacity, required Palette palette, required BackdropKind kind, required Size size}) {
  final recorder = ui.PictureRecorder(), canvas = Canvas(recorder), all = Offset.zero & size;
  canvas.drawRect(all, Paint()..color = palette.page);

  final strength = kind == BackdropKind.library
      ? opacity * (palette.isLight ? Effects.backdropLibraryOpacityLight : Effects.backdropLibraryOpacityDark)
      : opacity;
  final paint = Paint()
    ..filterQuality = FilterQuality.high
    ..color = Color.from(alpha: strength, red: 0, green: 0, blue: 0);
  final masked = kind != BackdropKind.player;
  if (masked) canvas.saveLayer(all, Paint());
  // The cover fills the screen, somewhat enlarged, with a bit more of its upper part.
  final side = Effects.backdropScale * size.longestSide, wide = Effects.backdropScale * size.width, high = Effects.backdropScale * size.height;
  final place = Rect.fromLTWH((size.width - wide) / 2 + (wide - side) * .5, (size.height - high) / 2 + (high - side) * Effects.backdropPositionY, side, side);
  canvas.drawImageRect(light, Rect.fromLTWH(0, 0, light.width.toDouble(), light.height.toDouble()), place, paint);
  if (masked) {
    final steps = kind == BackdropKind.page ? Fades.backdropPagePhone : Fades.backdropLibraryPhone;
    final fade = LinearGradient(
      begin: Alignment.topCenter,
      end: Alignment.bottomCenter,
      colors: [for (final (_, alpha) in steps) Color.from(alpha: alpha, red: 0, green: 0, blue: 0)],
      stops: [for (final (at, _) in steps) at],
    );
    canvas
      ..drawRect(
        all,
        Paint()
          ..blendMode = BlendMode.dstIn
          ..shader = fade.createShader(all),
      )
      ..restore();
  } else {
    _darkenEdges(canvas, size, palette.page);
  }

  final tile = Matrix4.identity().storage;
  canvas.drawRect(
    all,
    Paint()
      ..color = const Color.from(alpha: Effects.grainOpacity, red: 0, green: 0, blue: 0)
      ..blendMode = BlendMode.overlay
      ..shader = ImageShader(_grain!, TileMode.repeated, TileMode.repeated, tile),
  );
  final picture = recorder.endRecording(), image = picture.toImageSync(size.width.ceil(), size.height.ceil());
  picture.dispose();
  return image;
}

/// "radial-gradient(ellipse 120% 78% at 50% 40%, transparent 38%, page 130%)".
void _darkenEdges(Canvas canvas, Size size, Color page) {
  const end = 1.3;
  final centre = Offset(size.width * .5, size.height * .4), across = size.width * 1.2 * end, down = size.height * .78 * end;
  final ellipse = Matrix4.identity()
    ..translateByDouble(centre.dx, centre.dy, 0, 1)
    ..scaleByDouble(1, down / across, 1, 1);
  canvas.drawRect(
    Offset.zero & size,
    Paint()
      ..shader = ui.Gradient.radial(
        Offset.zero,
        across,
        [page.withValues(alpha: 0), page.withValues(alpha: Effects.nowVignetteOpacity)],
        [.38 / end, 1],
        TileMode.clamp,
        ellipse.storage,
      ),
  );
}
