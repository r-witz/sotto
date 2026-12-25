// The example app: one plain screen with a list, search, covers, play and seek.
//   Linux: SOTTO_DATA=/tmp/data SOTTO_MUSIC=~/Music flutter run -d linux
import 'dart:async';
import 'dart:io';

import 'package:flutter/material.dart' hide Row;
import 'package:flutter/material.dart' as m show Row;
import 'package:sotto/flutter.dart';

const silent = bool.fromEnvironment('SILENT');

Future<Sotto> openSotto() async {
  if (Platform.isAndroid || Platform.isIOS) return Phone.open(channel: 'Playback', silent: silent);
  final s = Sotto.open(dataFolder: Platform.environment['SOTTO_DATA']!, silent: silent), music = Platform.environment['SOTTO_MUSIC'];
  if (music != null && !s.folders.contains(music)) s.addFolder(music);
  if (s.source.type == SourceType.none) s.use(SourceType.local);
  return s;
}

Future<void> main() async {
  WidgetsFlutterBinding.ensureInitialized();
  final s = await openSotto();
  runApp(MaterialApp(theme: ThemeData.dark(), home: Home(s)));
  if (s.source.type == SourceType.local) s.scan(); // finds what is new since the last start
}

class Home extends StatefulWidget {
  const Home(this.sotto, {super.key, this.scroll});
  final Sotto sotto;
  final ScrollController? scroll;
  @override
  State<Home> createState() => _HomeState();
}

class _HomeState extends State<Home> {
  late final Sotto s = widget.sotto;
  late List<Item> _shown;
  String _typed = '';
  late final StreamSubscription<Event> _events;

  void _list() => _shown = _typed.isEmpty ? s.albums(sort: Sort.name) : s.search(_typed).tracks;

  @override
  void initState() {
    super.initState();
    _list();
    _events = s.events.listen((e) {
      if (e.type == EventType.library || e.type == EventType.source) setState(_list);
      if (e.type == EventType.covers) setState(() {});
    });
  }

  @override
  void dispose() {
    unawaited(_events.cancel());
    super.dispose();
  }

  Future<void> _addFolder() async {
    final folder = await Phone.pickFolder();
    if (folder == null) return;
    s.addFolder(folder);
    if (s.source.type == SourceType.none) s.use(SourceType.local);
  }

  @override
  Widget build(BuildContext context) => Scaffold(
    appBar: AppBar(
      title: TextField(
        decoration: const InputDecoration(hintText: 'Search'),
        onChanged: (text) => setState(() {
          _typed = text;
          _list();
        }),
      ),
      actions: [if (Platform.isAndroid) IconButton(onPressed: _addFolder, icon: const Icon(Icons.create_new_folder))],
    ),
    body: Column(
      children: [
        Expanded(
          child: ListView.builder(controller: widget.scroll, itemExtent: 64, itemCount: _shown.length, itemBuilder: (context, i) => _Line(s, _shown[i])),
        ),
        _Player(s),
      ],
    ),
  );
}

class _Line extends StatelessWidget {
  const _Line(this.s, this.item);
  final Sotto s;
  final Item item;
  @override
  Widget build(BuildContext context) {
    final (title, artist, cover) = switch (item) {
      Album a => (a.title, a.artistName, a.cover),
      Track t => (t.title, t.artistName, t.cover),
      _ => ('', '', 0),
    };
    return ListTile(leading: Cover(s, cover, 48), title: Text(title, maxLines: 1), subtitle: Text(artist, maxLines: 1), onTap: () => s.play(item));
  }
}

class Cover extends StatelessWidget {
  const Cover(this.s, this.cover, this.side, {super.key});
  final Sotto s;
  final int cover;
  final double side;
  @override
  Widget build(BuildContext context) => SizedBox.square(
    dimension: side,
    child: cover == 0
        ? null
        : Image(image: CoverImage(s, cover, (side * MediaQuery.devicePixelRatioOf(context)).round()), errorBuilder: (_, _, _) => const Placeholder()),
  );
}

class _Player extends StatefulWidget {
  const _Player(this.s);
  final Sotto s;
  @override
  State<_Player> createState() => _PlayerState();
}

class _PlayerState extends State<_Player> {
  late PlayerState p = widget.s.player;
  late final StreamSubscription<Event> _events;
  Timer? _tick; // runs only while music plays and the app is visible
  double? _dragged;
  late final AppLifecycleListener _life;
  bool _seen = true;

  @override
  void initState() {
    super.initState();
    _events = widget.s.events.listen((e) {
      if (const {EventType.player, EventType.track, EventType.covers}.contains(e.type)) _update();
    });
    _life = AppLifecycleListener(
      onHide: () {
        FocusManager.instance.primaryFocus?.unfocus(); // a focused text field keeps blinking in the background and wakes the app twice a second
        _show(false);
      },
      onShow: () => _show(true),
    );
    _update();
  }

  void _show(bool seen) {
    _seen = seen;
    _update();
  }

  void _update() {
    p = widget.s.player;
    final run = p.playing && _seen;
    if (!run) _tick?.cancel();
    if (!run) _tick = null;
    if (run) _tick ??= Timer.periodic(const Duration(milliseconds: 250), (_) => setState(() {}));
    if (_seen) setState(() {});
  }

  @override
  void dispose() {
    _tick?.cancel();
    _life.dispose();
    unawaited(_events.cancel());
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final s = widget.s, t = p.track == 0 ? null : s.track(p.track);
    if (t == null) return const SizedBox();
    final most = p.length.inMilliseconds.toDouble();
    return SafeArea(
      child: m.Row(
        children: [
          Cover(s, t.cover, 64),
          Expanded(
            child: Column(
              mainAxisSize: MainAxisSize.min,
              children: [
                Text('${t.title} · ${t.artistName}', maxLines: 1),
                Slider(
                  max: most,
                  value: (_dragged ?? Sotto.positionOf(p).inMilliseconds.toDouble()).clamp(0, most),
                  onChanged: (to) => setState(() => _dragged = to),
                  onChangeEnd: (to) {
                    _dragged = null;
                    s.seek(Duration(milliseconds: to.round()));
                  },
                ),
              ],
            ),
          ),
          IconButton(onPressed: p.canPrevious ? s.previous : null, icon: const Icon(Icons.skip_previous)),
          IconButton(onPressed: () => s.setPlaying(!p.playing), icon: Icon(p.playing ? Icons.pause : Icons.play_arrow)),
          IconButton(onPressed: p.canNext ? s.next : null, icon: const Icon(Icons.skip_next)),
        ],
      ),
    );
  }
}
