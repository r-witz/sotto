import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show SourceType, Sotto;

import '../backdrop/bake.dart';
import '../design/motion.dart';
import '../design/palette.dart';
import '../design/styles.dart';
import '../music/device.dart';
import '../music/music.dart';
import '../music/sources.dart';
import '../pages/welcome_page.dart';
import '../shared/texts.dart';
import '../widgets/empty.dart';
import '../widgets/press.dart';
import 'back.dart';
import 'scrolling.dart';
import 'shell.dart';
import '../widgets/words.dart';

/// The app. [open] opens the library: on a phone with Phone.open.
class SottoApp extends StatefulWidget {
  const SottoApp({required this.open, required this.back, this.device = const Device(), super.key});
  final Future<Sotto> Function() open;
  final Device device;
  final Back back;
  @override
  State<SottoApp> createState() => _SottoAppState();
}

class _SottoAppState extends State<SottoApp> {
  Music? _music;
  bool _failed = false;

  @override
  void initState() {
    super.initState();
    // Covers are small and quickly loaded again, so the memory is for the music.
    PaintingBinding.instance.imageCache.maximumSizeBytes = 32 << 20;
    unawaited(_open());
  }

  Future<void> _open() async {
    setState(() => _failed = false);
    try {
      final (sotto, _) = await (widget.open(), loadGrain()).wait;
      if (!mounted) return sotto.close();
      sotto.useKnown();
      setState(() => _music = Music(sotto, device: widget.device));
    } on Object catch (e, stack) {
      FlutterError.reportError(FlutterErrorDetails(exception: e, stack: stack, library: 'sotto'));
      if (mounted) setState(() => _failed = true);
    }
  }

  @override
  void dispose() {
    _music?.close();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => WidgetsApp(
    title: Texts.appName,
    color: Palette.dark.page,
    debugShowCheckedModeBanner: false,
    // Flutter would tell Android what its navigators can do. They do not know of the full player and the sheets, so [Back] does it.
    onNavigationNotification: (_) => true,
    builder: (context, _) => BackScope(
      back: widget.back,
      child: switch (_music) {
        final music? => MusicScope(
          music: music,
          child: ValueListenableBuilder(
            valueListenable: music.theme,
            builder: (context, theme, _) => _Themed(
              theme: theme,
              child: ValueListenableBuilder(
                valueListenable: music.source,
                builder: (context, source, _) => AnimatedSwitcher(
                  duration: Motion.fadeOf(context, Times.pageFade),
                  // The old one stays below until the new one covers it, so that nothing gets dark in between.
                  switchOutCurve: const Threshold(0),
                  child: music.sotto.source.type == SourceType.none ? const WelcomePage() : const Shell(),
                ),
              ),
            ),
          ),
        ),
        null => _Themed(
          theme: '',
          child: _failed ? _Failed(onAgain: _open) : const SizedBox.expand(),
        ),
      },
    ),
  );
}

/// The colours of the theme, and what Flutter needs around every page.
class _Themed extends StatelessWidget {
  const _Themed({required this.theme, required this.child});
  final String theme;
  final Widget child;

  @override
  Widget build(BuildContext context) {
    final light = switch (theme) {
      'light' => true,
      'dark' => false,
      _ => MediaQuery.platformBrightnessOf(context) == Brightness.light,
    };
    final palette = PaletteOfApp.of(light: light, contrast: MediaQuery.highContrastOf(context)), icons = light ? Brightness.dark : Brightness.light;
    return AnnotatedRegion(
      value: SystemUiOverlayStyle(
        statusBarColor: const Color(0x00000000),
        statusBarIconBrightness: icons,
        statusBarBrightness: light ? Brightness.light : Brightness.dark,
        systemNavigationBarColor: const Color(0x00000000),
        systemNavigationBarIconBrightness: icons,
        systemNavigationBarContrastEnforced: false,
      ),
      child: Tint(
        palette: palette,
        accent: palette.neutral,
        child: ColoredBox(
          color: palette.page,
          child: DefaultTextStyle(
            style: types.body.inColor(palette.text),
            child: ScrollConfiguration(
              behavior: const Scrolling(),
              child: Overlay.wrap(child: child),
            ),
          ),
        ),
      ),
    );
  }
}

/// The library could not be opened, for example because the disk is full.
class _Failed extends StatelessWidget {
  const _Failed({required this.onAgain});
  final VoidCallback onAgain;

  @override
  Widget build(BuildContext context) => Padding(
    padding: MediaQuery.paddingOf(context),
    child: Align(
      alignment: Alignment.topLeft,
      child: Empty(
        title: Texts.problemLibraryFailed,
        action: Press(
          onTap: onAgain,
          child: Padding(
            padding: const EdgeInsets.symmetric(vertical: 12),
            child: Words(Texts.problemTryAgain, types.button, color: context.palette.text),
          ),
        ),
      ),
    ),
  );
}
