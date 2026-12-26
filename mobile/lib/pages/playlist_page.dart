import 'package:flutter/services.dart' show LogicalKeyboardKey;
import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart' show EventType, Item, Kind, Playlist, Rows, Sotto, Track;

import '../app/back_step.dart';
import '../design/motion.dart';
import '../design/palette.dart';
import '../design/shadow.dart';
import '../design/styles.dart';
import '../menus/item_menu.dart';
import '../music/music.dart';
import '../music/words.dart';
import '../shared/texts.dart';
import '../widgets/artwork.dart';
import '../widgets/buttons.dart';
import '../widgets/empty.dart';
import '../widgets/glyph.dart';
import '../widgets/reorder.dart';
import '../widgets/scale.dart';
import '../widgets/search_field.dart';
import '../widgets/text_edit.dart';
import '../widgets/toast.dart';
import '../widgets/track_list.dart';
import '../widgets/track_row.dart';
import 'item_head.dart';
import 'page_frame.dart';

/// A playlist, or the liked tracks. While it is being edited, its rows are moved and removed instead of played.
class PlaylistPage extends StatefulWidget {
  const PlaylistPage(this.id, {this.editing = false, super.key});
  final int id;

  /// Whether it opens ready to be edited.
  final bool editing;

  @override
  State<PlaylistPage> createState() => _PlaylistPageState();
}

class _PlaylistPageState extends State<PlaylistPage> with SingleTickerProviderStateMixin {
  late final Sotto _sotto = Music.of(context).sotto;

  /// Kept, because a name is also saved while the page goes away.
  late final ToastsState _toasts = Toasts.of(context);
  late final Gap _gap;
  final _find = TextEditingController();
  late bool _editing = widget.editing;
  bool _finding = false;

  bool get _liked => widget.id == Item.liked.id;

  /// Numbers that stay with the tracks while they are moved, because a track can be in a playlist twice.
  List<int> _marks = [];
  int _nextMark = 0;

  @override
  void initState() {
    super.initState();
    _gap = Gap(this);
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    _toasts;
  }

  @override
  void dispose() {
    _gap.dispose();
    _find.dispose();
    super.dispose();
  }

  void _edit() => setState(() {
    _editing = true;
    _finding = false;
    _find.clear();
  });

  void _stopEditing() => setState(() => _editing = false);

  void _openFind() => setState(() => _finding = true);

  void _closeFind() => setState(() {
    _finding = false;
    _find.clear();
  });

  void _rename(Playlist playlist, String to) {
    final name = to.trim();
    if (name.isEmpty || name == playlist.title) return;
    _toasts.remember(_sotto.renamePlaylist(playlist.id, name));
  }

  void _remove(Rows<Track> tracks, int index) {
    final track = tracks[index], change = _sotto.removeFromPlaylist(widget.id, index);
    if (change == 0) return;
    if (index < _marks.length) _marks.removeAt(index);
    _gap.close(context, index);
    _toasts.show(Texts.messageRemovedFromPlaylist(track.title), undo: change);
    setState(() {});
  }

  void _move(int from, int to) {
    final change = _sotto.moveInPlaylist(widget.id, from, to);
    if (change == 0) return;
    _toasts.remember(change);
    // The list is asked for again at once: until the event comes the row would jump back.
    setState(() => _marks.insert(to, _marks.removeAt(from)));
  }

  void _keepMarks(int count) {
    if (_marks.length == count) return;
    _marks = [for (var i = 0; i < count; i++) _nextMark++];
  }

  @override
  Widget build(BuildContext context) {
    final find = _find.text.trim();
    return BackStep(
      open: _finding,
      onBack: _closeFind,
      child: BackStep(
        open: _editing,
        onBack: _stopEditing,
        child: Ask(
          when: const {EventType.library, EventType.likes, EventType.playlists},
          read: (sotto) => (sotto.playlist(widget.id), sotto.tracks(of: Item(Kind.playlist, widget.id), find: find)),
          builder: (context, all) {
            final (playlist, tracks) = all;
            if (playlist == null) {
              return const PageFrame(
                title: '',
                slivers: [
                  SliverToBoxAdapter(child: SizedBox(height: PageFrame.bar)),
                  SliverToBoxAdapter(child: Empty(title: Texts.playlistGone)),
                ],
              );
            }
            return PageFrame(
              title: playlist.name,
              titleLeaves: 270,
              actions: [
                if (_editing)
                  DoneButton(text: Texts.playlistDone, onTap: _stopEditing)
                else
                  RoundButton(
                    SottoIcons.more,
                    label: Texts.playerMoreFor(playlist.name),
                    onTap: () => showItemMenu(context, playlist, onEdit: _edit),
                  ),
              ],
              slivers: [
                SliverToBoxAdapter(child: _head(context, playlist)),
                if (tracks.isEmpty)
                  SliverToBoxAdapter(child: Center(child: _nothing(find)))
                else if (_editing)
                  _editList(tracks)
                else
                  TrackList(
                    tracks,
                    of: find.isEmpty ? playlist : null,
                    from: playlist,
                    find: find,
                    gap: _gap,
                    // With only some of the tracks shown, a number would mean another track.
                    onRemove: find.isEmpty && (playlist.canEdit || _liked) ? (i) => _remove(tracks, i) : null,
                  ),
              ],
            );
          },
        ),
      ),
    );
  }

  Widget _nothing(String find) => find.isNotEmpty
      ? const Empty(title: Texts.libraryNoTrackMatches, detail: Texts.libraryTryFewerWords)
      : Empty(title: _liked ? Texts.playlistLikedEmpty : Texts.playlistEmpty, detail: _liked ? Texts.playlistLikedEmptyDetail : Texts.playlistEmptyDetail);

  Widget _editList(Rows<Track> tracks) {
    _keepMarks(tracks.length);
    final high = CoverTrackRow.height(context), count = tracks.length;
    Widget row(int i) {
      final track = tracks[i];
      return _gap.around(
        index: i,
        extent: high,
        child: EditTrackRow(
          track: track,
          onRemove: () => _remove(tracks, i),
          handle: _liked ? null : ReorderHandle(index: i, label: Texts.playlistMoveTrack(track.title)),
          moves: _liked ? const {} : moves(i, count, _move),
        ),
      );
    }

    return _liked
        ? SliverFixedExtentList.builder(
            itemExtent: high,
            itemCount: count,
            itemBuilder: (context, i) => CallbackShortcuts(
              key: ValueKey(_marks[i]),
              bindings: {const SingleActivator(LogicalKeyboardKey.delete): () => _remove(tracks, i)},
              child: row(i),
            ),
          )
        : ReorderList(
            count: count,
            extent: high,
            padding: sizes.rowsMargin,
            covered: PageFrame.covered(context),
            keyOf: (i) => ValueKey(_marks[i]),
            onMove: _move,
            onRemove: (i) => _remove(tracks, i),
            row: (context, i) => row(i),
          );
  }

  Widget _head(BuildContext context, Playlist playlist) {
    final any = playlist.tracks > 0, on = any && !_editing;
    return ItemHead(
      picture: Art.playlist(playlist),
      plates: playlist.covers,
      title: _editing && !_liked ? _NameField(name: playlist.title, onDone: _stopEditing, onName: (name) => _rename(playlist, name)) : HeadTitle(playlist.name),
      facts: [any ? '${Texts.countTracks(playlist.tracks)}, ${lengthOf(playlist.length)}' : Texts.countTracks(0)],
      actions: _finding
          ? _Reveal(
              child: Padding(
                padding: EdgeInsets.symmetric(horizontal: sizes.pageMargin, vertical: (sizes.mainButtonHeight - sizes.roundButton) / 2),
                child: SearchField(
                  hint: Texts.libraryFindInThisPlaylist,
                  look: FieldLook.round,
                  text: _find,
                  autofocus: true,
                  onChanged: (_) => setState(() {}),
                  onClose: _closeFind,
                ),
              ),
            )
          : HeadActions([
              MainButton(icon: SottoIcons.play, text: Texts.albumPlay, onTap: on ? () => _sotto.play(playlist) : null),
              RoundButton(
                SottoIcons.shuffle,
                label: Texts.albumShuffle,
                size: sizes.roundButton,
                onTap: on ? () => _sotto.play(playlist, start: null, shuffle: true) : null,
              ),
              if (any) RoundButton(SottoIcons.search, label: Texts.libraryFindInThisPlaylist, size: sizes.roundButton, onTap: on ? _openFind : null),
            ]),
    );
  }
}

/// The name of a playlist while it is edited. It is kept when the user leaves the field. An empty one is not.
class _NameField extends StatefulWidget {
  const _NameField({required this.name, required this.onName, required this.onDone});
  final String name;
  final ValueChanged<String> onName;
  final VoidCallback onDone;

  @override
  State<_NameField> createState() => _NameFieldState();
}

class _NameFieldState extends State<_NameField> {
  late final _text = TextEditingController(text: widget.name);
  late final _focus = FocusNode()..addListener(_left);

  void _left() {
    if (!_focus.hasFocus) {
      _keep();
      if (_text.text.trim().isEmpty) _text.text = widget.name;
    }
    setState(() {});
  }

  void _keep() {
    if (_text.text.trim().isNotEmpty) widget.onName(_text.text);
  }

  @override
  void initState() {
    super.initState();
    // Only a new playlist asks for its name at once. Otherwise the keyboard would cover the rows.
    if (widget.name.startsWith(Texts.playlistNewName)) {
      _text.selection = TextSelection(baseOffset: 0, extentOffset: widget.name.length);
      WidgetsBinding.instance.addPostFrameCallback((_) => _focus.requestFocus());
    }
  }

  @override
  void deactivate() {
    _keep();
    super.deactivate();
  }

  @override
  void dispose() {
    _text.dispose();
    _focus.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext context) {
    final palette = context.palette;
    return Padding(
      padding: EdgeInsets.fromLTRB(sizes.pageMargin - sizes.nameFieldPadding, 0, sizes.pageMargin - sizes.nameFieldPadding, 6),
      child: Panel(
        color: palette.card,
        radius: BorderRadius.circular(sizes.nameFieldRadius),
        shadows: _focus.hasFocus ? palette.shadowFieldFocus : palette.shadowField,
        child: SizedBox(
          height: scaled(context, 40, texts: 32),
          child: Padding(
            padding: EdgeInsets.symmetric(horizontal: sizes.nameFieldPadding),
            child: Center(
              child: TextEdit(text: _text, focus: _focus, style: types.albumTitle, label: Texts.playlistName, align: TextAlign.center, onDone: _focus.unfocus),
            ),
          ),
        ),
      ),
    );
  }
}

/// Shows something from its right end to its left, as if the button there grew into it.
class _Reveal extends StatelessWidget {
  const _Reveal({required this.child});
  final Widget child;

  @override
  Widget build(BuildContext context) => TweenAnimationBuilder(
    tween: Tween<double>(begin: Motion.of(context, Times.finderPhone) == Duration.zero ? 1 : .14, end: 1),
    duration: Motion.of(context, Times.finderPhone),
    curve: Motion.ease,
    child: child,
    builder: (context, part, child) => part == 1 ? ClipRRect(clipBehavior: Clip.none, child: child) : ClipRRect(clipper: _FromRight(part), child: child),
  );
}

class _FromRight extends CustomClipper<RRect> {
  const _FromRight(this.part);
  final double part;

  @override
  RRect getClip(Size size) {
    final margin = sizes.pageMargin, width = size.width - 2 * margin, high = sizes.roundButton, top = (size.height - high) / 2;
    return RRect.fromLTRBR(margin + width * (1 - part), top, size.width - margin, top + high, Radius.circular(high / 2));
  }

  @override
  bool shouldReclip(_FromRight old) => part != old.part;
}
