// Sotto, the class that apps use, and the lists, search results and queue it returns. Each method is a thin layer over one function of sotto.h.
import 'dart:async';
import 'dart:collection';
import 'dart:convert';
import 'dart:ffi';
import 'dart:isolate';
import 'dart:typed_data';

import 'package:ffi/ffi.dart';

import 'http.dart';
import 'native.dart';
import 'sotto_h.dart';
import 'types.dart';

/// An open Sotto library, in one data folder. It belongs to the isolate that opened it, and is closed when that isolate ends, for example at a hot
/// restart.
final class Sotto implements Finalizable {
  Sotto._(this._native) : _s = _native.ref.s, _memory = (_native.cast<Uint8>() + (sizeOf<sotto_dart>() - 8192)) {
    _closer.attach(this, _native.cast(), detach: this);
  }

  /// Opens the library in [dataFolder]. Throws a [SottoException] when the folder cannot be used, for example with [Problem.inUse],
  /// [Problem.notAllowed] or [Problem.noMemory].
  ///
  /// - [dataFolder] holds what must not be lost.
  /// - [cacheFolder] holds what may be deleted at any time. By default it is inside [dataFolder].
  /// - [deviceName] is the name that servers show for this device.
  /// - [cacheBytes] limits the size of [cacheFolder]. 0 stands for 1 GB.
  /// - [pictureMemory] limits the memory, in bytes, for pictures that were made and may be asked for again. 0 stands for 24 MB on phones and 64 MB
  ///   elsewhere. An app that keeps the covers it draws, as Flutter's image cache does, needs 8 MB.
  /// - [silent] opens no sound card, but time passes as if music played. For tests.
  factory Sotto.open({
    required String dataFolder,
    String? cacheFolder,
    String? deviceName,
    int cacheBytes = 0,
    int pictureMemory = 0,
    int threads = 0,
    bool silent = false,
  }) => using((a) {
    if (sotto_layout() != SOTTO_LAYOUT) {
      throw StateError('The libraries in native/out were built from another sotto.h than this package. Build them again with tool/build.sh.');
    }
    final port = RawReceivePort();
    final config = a<sotto_config>(), out = a<Pointer<sotto_dart>>();
    config.ref
      ..layout = SOTTO_LAYOUT
      ..data_folder = a.text(dataFolder)
      ..cache_folder = cacheFolder == null ? nullptr : a.text(cacheFolder)
      ..device_name = deviceName == null ? nullptr : a.text(deviceName)
      ..host = nullptr
      ..manual = 0
      ..threads = threads
      ..silent = silent ? 1 : 0
      ..cache_bytes = cacheBytes
      ..picture_memory = pictureMemory;
    final problem = Problem.of(sotto_dart_open(config, NativeApi.postCObject.cast(), port.sendPort.nativePort, out));
    if (problem != Problem.ok) {
      port.close();
      throw SottoException(problem);
    }
    final s = Sotto._(out.value).._port = port;
    port.handler = s._onMessage;
    return s;
  });

  static final _closer = NativeFinalizer(Native.addressOf<NativeFunction<Void Function(Pointer<sotto_dart>)>>(sotto_dart_close).cast());

  Pointer<sotto_dart> _native;
  Pointer<sotto> _s;

  /// 8 KB for the arguments and the answer of one call. [close] frees it, so use it only through [_room], which checks for that.
  final Pointer<Uint8> _memory;
  late final RawReceivePort _port;
  late final _http = Http(head: _httpHead, body: _httpBody, done: (id, problem) => sotto_http_done(_s, id, -problem.index));
  final _events = StreamController<Event>.broadcast(sync: true);
  final _texts = HashMap<int, String>();

  /// Counters that go up when rows have to be read again, and when another source comes into use.
  int _changes = 0, _sources = 0;

  /// The number of the current picture of each cover: [_pictures] for covers whose picture has changed, [_picture] for all others.
  final _pictures = HashMap<int, int>();
  int _picture = 0, _lastPicture = 0;

  bool get isClosed => _s == nullptr;

  Pointer<sotto> get _open => isClosed ? throw StateError('Sotto was closed') : _s;
  Pointer<Uint8> get _room {
    _open;
    return _memory;
  }

  Pointer<T> _out<T extends NativeType>() => _room.cast();

  /// Saves, and frees everything. Rows and pictures that were already read stay valid; reading more throws a [StateError].
  void close() {
    if (isClosed) return;
    _port.close();
    _closer.detach(this);
    _http.close();
    _s = nullptr;
    _changes++;
    sotto_dart_close(_native);
    _native = nullptr;
    _texts.clear();
    scheduleMicrotask(_events.close); // not now: a listener may have called this
  }

  /// Saves now, and frees memory that can be filled again. Call it when the app goes to the background.
  void rest() {
    sotto_rest(_open);
    _texts.clear();
  }

  /// Allows measuring the loudness of tracks that do not state it. Allow it while the device charges or is idle.
  void allowMeasuring(bool allowed) => sotto_measure(_open, allowed ? 1 : 0);

  // ---- Events ----

  /// Everything that happens. Listeners are called synchronously.
  Stream<Event> get events => _events.stream;

  static const _changesNoRow = {
    EventType.signIn, EventType.scan, EventType.player, EventType.queue, EventType.outputs, EventType.picture, EventType.lyrics, EventType.covers, //
  };

  void _onMessage(Object? message) {
    if (message is List<Object?>) return _http.start(message);
    if (message is int) return _http.cancel(message);
    final e = _out<sotto_event>(), all = <Event>[];
    while (sotto_next_event(_s, e) != 0) {
      final event = Event(EventType.values[e.ref.type], Kind.values[e.ref.kind], e.ref.id, Problem.of(e.ref.problem));
      if (event.type == EventType.source) {
        _sources++;
        _texts.clear();
      }
      if (event.type == EventType.source || (event.type == EventType.covers && event.id == 0)) {
        _pictures.clear();
        _picture = ++_lastPicture;
      } else if (event.type == EventType.covers) {
        _pictures[event.id] = ++_lastPicture;
      }
      if (!_changesNoRow.contains(event.type)) _changes++;
      all.add(event);
    }
    for (final event in all) {
      if (isClosed) return;
      _events.add(event);
    }
  }

  void _httpHead(int id, int status, List<String> headers) => using((a) {
    final all = a<Pointer<Char>>(headers.length + 1);
    for (final (i, text) in headers.indexed) {
      all[i] = a.text(text);
    }
    all[headers.length] = nullptr;
    sotto_http_head(_s, id, status, all);
  });

  void _httpBody(int id, Uint8List bytes) {
    final copy = malloc<Uint8>(bytes.length + 1)..asTypedList(bytes.length).setAll(0, bytes);
    sotto_http_body(_s, id, copy.cast(), bytes.length);
    malloc.free(copy);
  }

  // ---- Where the music comes from ----

  Source get source {
    final o = _out<sotto_source>();
    sotto_get_source(_open, o);
    return _source(o.ref);
  }

  /// What is known of a source that is not in use, or null when [signIn] is needed first.
  Source? known(SourceType type) {
    final o = _out<sotto_source>();
    return sotto_get_known(_open, type.index, o) == 0 ? null : _source(o.ref);
  }

  Source _source(sotto_source o) => (
    type: SourceType.values[o.type],
    name: textAt(o.name),
    address: textAt(o.address),
    user: textAt(o.user),
    canDownload: o.can_download != 0,
    canChooseQuality: o.can_choose_quality != 0,
    savesAlbums: o.saves_albums != 0,
    connected: o.connected != 0,
  );

  /// Switches to local files, or to a server that the user has signed in to. [EventType.source] follows when it is ready.
  void use(SourceType type) => _check(type == SourceType.local ? sotto_use_files(_open) : sotto_use_server(_open, type.index));

  List<String> get folders => [for (var i = 0, n = sotto_folder_count(_open); i < n; i++) textAt(sotto_folder(_s, i))];
  void addFolder(String path) => _check(using((a) => sotto_add_folder(_open, a.text(path))));
  void removeFolder(String path) => _check(using((a) => sotto_remove_folder(_open, a.text(path))));

  /// Looks for new, changed and removed music. [thorough] reads every file again, even when its size and date are the same.
  void scan({bool thorough = false}) => _check(sotto_scan(_open, thorough ? 1 : 0));
  ScanState get scanState {
    final o = _out<sotto_scan_state>();
    sotto_get_scan(_open, o);
    final t = o.ref;
    return (
      running: t.running != 0,
      done: t.done,
      total: t.total,
      added: t.added,
      changed: t.changed,
      removed: t.removed,
      unreadable: t.unreadable,
      problem: Problem.of(t.problem),
    );
  }

  /// Signs in, and switches to the server when that works. [EventType.signIn] and [signInState] report the progress.
  ///
  /// Plex, and Jellyfin without a password, give a code in [signInState] that the user enters in a browser.
  void signIn(SourceType type, {String address = '', String user = '', String password = ''}) =>
      _check(using((a) => sotto_sign_in(_open, type.index, a.text(address), a.text(user), a.text(password))));
  void cancelSignIn() => sotto_cancel_sign_in(_open);

  /// Forgets the token, and deletes everything stored here about servers of that type: lists, covers, downloads, and changes that were not sent yet.
  void signOut(SourceType type) => sotto_sign_out(_open, type.index);
  SignInState get signInState {
    final o = _out<sotto_sign_in_state>();
    sotto_get_sign_in(_open, o);
    final t = o.ref;
    return (type: SourceType.values[t.type], running: t.running != 0, problem: Problem.of(t.problem), code: textAt(t.code), link: textAt(t.link));
  }

  /// Tells the library whether the current connection is metered.
  void setMetered(bool metered) => sotto_set_metered(_open, metered ? 1 : 0);

  // ---- Lists ----

  /// The tracks of an album, a playlist or anything else. With [find], only those that contain all of its words.
  Rows<Track> tracks({Item of = Item.everything, Sort sort = Sort.own, Filter filter = Filter.none, String find = ''}) =>
      _list(Kind.track, of, sort, filter, find, _readTracks);
  Rows<Album> albums({Item of = Item.everything, Sort sort = Sort.own, Filter filter = Filter.none, String find = ''}) =>
      _list(Kind.album, of, sort, filter, find, _readAlbums);
  Rows<Artist> artists({Item of = Item.everything, Sort sort = Sort.own, Filter filter = Filter.none, String find = ''}) =>
      _list(Kind.artist, of, sort, filter, find, _readArtists);
  Rows<Playlist> playlists({Sort sort = Sort.own, String find = ''}) => _list(Kind.playlist, Item.everything, sort, Filter.none, find, _readPlaylists);
  Rows<Tile> genres() => _list(Kind.genre, Item.everything, Sort.own, Filter.none, '', _readTiles);
  Rows<Tile> decades() => _list(Kind.decade, Item.everything, Sort.own, Filter.none, '', _readTiles);

  /// The most played tracks of an artist. When none was played, liked tracks come first.
  Rows<Track> mostPlayed(int artist, int limit) => _rows(sotto_most_played(_open, artist, limit), _readTracks);
  Rows<Album> similarAlbums(int album, int limit) => _rows(sotto_similar(_open, Kind.album.index, album, limit), _readAlbums);
  Rows<Artist> similarArtists(int artist, int limit) => _rows(sotto_similar(_open, Kind.artist.index, artist, limit), _readArtists);

  /// How long these tracks are together, from index [start] on. For what is still to come: `lengthOf(queue.tracks, queue.current + 1)`.
  Duration lengthOf(Rows<Track> tracks, [int start = 0]) => using((a) {
    final ids = tracks._ids.skip(start).toList(), at = a<Uint32>(ids.length + 1)..asTypedList(ids.length).setAll(0, ids);
    return Duration(milliseconds: sotto_length_of(_open, at, ids.length));
  });

  /// Where each letter or year begins in a list that was requested with this [sort], for a fast scroll bar. [Sort.own] has no marks.
  List<Mark> marks(Rows<Item> list, Sort sort) => using((a) {
    const most = 512;
    final ids = a<Uint32>(list.length + 1)..asTypedList(list.length).setAll(0, list._ids), out = a<sotto_mark>(most);
    final count = sotto_get_marks(_open, list._kinds.first, ids, list.length, sort.index, out, most);
    return [for (var i = 0; i < count; i++) (index: out[i].index, value: out[i].value)];
  });

  Rows<Row> get pins => _rows(sotto_pins(_open), _readRows);

  /// The albums, playlists and artists that were played, the latest first.
  Rows<Row> recent(int limit) => _rows(sotto_recent(_open, limit), _readRows);
  Rows<Row> get recentSearches => _rows(sotto_recent_searches(_open), _readRows);

  /// The content of a section of the home page, without what is pinned or playing. Do not show an empty section.
  Rows<Row> home(Section section, int limit) => _rows(sotto_home(_open, section.index, limit), _readRows);

  /// The order of the first four sections, and whether each is shown.
  List<(Section, bool)> get homeOrder {
    sotto_get_home_order(_open, _room, _room + 4);
    return [for (var i = 0; i < 4; i++) (Section.values[_room[i]], _room[i + 4] != 0)];
  }

  set homeOrder(List<(Section, bool)> order) {
    if (order.length != 4) throw ArgumentError.value(order, 'order', 'has not four sections');
    for (final (i, (section, shown)) in order.indexed) {
      _room[i] = section.index;
      _room[i + 4] = shown ? 1 : 0;
    }
    sotto_set_home_order(_open, _room, _room + 4);
  }

  /// The track, or null when the id does not exist. The methods below do the same.
  Track? track(int id) => _one(Kind.track, id, _readTracks);
  Album? album(int id) => _one(Kind.album, id, _readAlbums);
  Artist? artist(int id) => _one(Kind.artist, id, _readArtists);
  Playlist? playlist(int id) => _one(Kind.playlist, id, _readPlaylists);
  Row? row(Item item) => _one(item.kind, item.id, _readRows);

  /// The path of the file, or '' for a track on a server.
  String trackPath(int track) => textAt(sotto_track_path(_open, track));

  Rows<T> _list<T extends Item>(Kind what, Item of, Sort sort, Filter filter, String find, _Read<T> read) =>
      using((a) => _rows(sotto_get_list(_open, what.index, of.kind.index, of.id, sort.index, filter.index, find.isEmpty ? nullptr : a.text(find)), read));

  Rows<T> _rows<T extends Item>(Pointer<sotto_list> list, _Read<T> read) {
    if (list == nullptr) throw const SottoException(Problem.noMemory);
    final rows = _copy(list.ref, read);
    sotto_free_list(list);
    return rows;
  }

  Rows<T> _copy<T extends Item>(sotto_list l, _Read<T> read) => Rows._(
    this,
    read,
    Uint32List.fromList(l.ids.asTypedList(l.count)),
    l.kinds == nullptr ? (Uint8List(1)..[0] = l.kind) : Uint8List.fromList(l.kinds.asTypedList(l.count)),
  );

  T? _one<T extends Item>(Kind kind, int id, _Read<T> read) {
    final row = read(this, Uint32List(1)..[0] = id, Uint8List(1)..[0] = kind.index, 0, 1).first;
    return row.exists ? row : null;
  }

  // ---- Search ----

  /// Searches everything, and returns at most [limit] results of each kind. Accents, case and punctuation do not matter, words may be incomplete,
  /// and small typing errors are forgiven.
  Results search(String text, {int limit = 50}) {
    final r = using((a) => sotto_search(_open, a.text(text), limit));
    if (r == nullptr) throw const SottoException(Problem.noMemory);
    final t = r.ref;
    final results = Results._(
      Item(Kind.values[t.best_kind], t.best),
      _copy(t.tracks, _readTracks),
      _copy(t.albums, _readAlbums),
      _copy(t.artists, _readArtists),
      _copy(t.playlists, _readPlaylists),
      Uint32List.fromList(t.matches.asTypedList(t.playlists.count)),
      _copy(t.lyrics, _readTracks),
      [
        for (var i = 0; i < t.lyrics.count; i++)
          (index: t.lines[i], text: textAt(t.texts[i]), time: t.times[i] == 0xffffffff ? null : Duration(milliseconds: t.times[i])),
      ],
    );
    sotto_free_results(r);
    return results;
  }

  /// The parts of [text] that a search for [query] matches, as (start, end), for showing them in bold.
  static List<(int, int)> highlight(String text, String query) => using((a) {
    const most = 32;
    final bytes = utf8.encode(text), pairs = a<Uint32>(most * 2);
    final count = sotto_highlight(a.bytes(bytes).cast(), a.text(query), pairs, most);
    int at(int byte) => utf8.decode(Uint8List.sublistView(bytes, 0, byte), allowMalformed: true).length;
    return [for (var i = 0; i < count; i++) (at(pairs[i * 2]), at(pairs[i * 2] + pairs[i * 2 + 1]))];
  });

  /// Adds something that was opened from the results to [recentSearches].
  void rememberSearch(Item item) => sotto_remember_search(_open, item.kind.index, item.id);

  /// Removes something from [recentSearches]. [Item.nothing] removes all.
  int forgetSearch(Item item) => sotto_forget_search(_open, item.kind.index, item.id);

  // ---- Changes made by the user. The int they return is a number for [undo], which knows the last 32 changes. 0: nothing was changed ----

  bool undo(int change) => _changed(sotto_undo(_open, change)) == 0;
  int like(Item item, bool liked) => _changed(sotto_like(_open, item.kind.index, item.id, liked ? 1 : 0));

  /// Returns the id of the new playlist. Throws [Problem.notFound] while no source is in use, because a playlist belongs to a source.
  int newPlaylist(String title) {
    final id = _changed(using((a) => sotto_new_playlist(_open, a.text(title))));
    return id != 0 ? id : throw SottoException(source.type == SourceType.none ? Problem.notFound : Problem.noMemory);
  }

  int renamePlaylist(int playlist, String title) => _changed(using((a) => sotto_rename_playlist(_open, playlist, a.text(title))));
  int deletePlaylist(int playlist) => _changed(sotto_delete_playlist(_open, playlist));

  /// Adds a track, or all tracks of an album, artist or playlist.
  int addToPlaylist(int playlist, Item item) => _changed(sotto_playlist_add(_open, playlist, item.kind.index, item.id));
  int removeFromPlaylist(int playlist, int index, [int count = 1]) => _changed(sotto_playlist_remove(_open, playlist, index, count));
  int moveInPlaylist(int playlist, int from, int to) => _changed(sotto_playlist_move(_open, playlist, from, to));

  static const mostPins = 9;

  /// Pins or unpins something. Also returns 0 when there are already [mostPins] pins.
  int pin(Item item, bool pinned) => sotto_pin(_open, item.kind.index, item.id, pinned ? 1 : 0);
  int movePin(int from, int to) => sotto_move_pin(_open, from, to);

  /// Downloads something to this device, or removes the download.
  int download(Item item, bool keep) => _changed(sotto_download(_open, item.kind.index, item.id, keep ? 1 : 0));

  /// The progress of a download. [Item.everything] gives all that are running.
  DownloadState downloadState(Item item) {
    final o = _out<sotto_download_state>();
    sotto_get_download(_open, item.kind.index, item.id, o);
    final t = o.ref;
    return (
      tracks: t.tracks,
      done: t.done,
      bytes: t.bytes,
      bytesDone: t.bytes_done,
      running: t.running != 0,
      problem: Problem.of(t.problem),
      waiting: t.waiting != 0,
    );
  }

  /// A small value that the app has stored under [key], for example 'theme', or '' when there is none.
  String note(String key) => using((a) => textAt(sotto_get_note(_open, a.text(key))));
  void setNote(String key, String? value) => using((a) => sotto_set_note(_open, a.text(key), value == null ? nullptr : a.text(value)));

  int _changed(int answer) {
    _changes++;
    return answer;
  }

  // ---- The player ----

  /// Replaces the queue with all tracks of [item] and plays from index [start]. With [shuffle] that track comes first and the others follow in random
  /// order. null starts with any track.
  void play(Item item, {int? start = 0, bool shuffle = false}) => _check(sotto_play(_open, item.kind.index, item.id, start ?? _any, shuffle ? 1 : 0));

  /// Plays tracks in the order of a page. [from] is the page they were on, which then appears in [recent]. Use [Item.nothing] for search results.
  void playTracks(Rows<Track> tracks, {int? start = 0, bool shuffle = false, Item from = Item.nothing}) {
    tracks._checkSource();
    final s = _open, ids = malloc<Uint32>(tracks.length + 1)..asTypedList(tracks.length).setAll(0, tracks._ids);
    final problem = sotto_play_tracks(s, ids, tracks.length, start ?? _any, shuffle ? 1 : 0, from.kind.index, from.id);
    malloc.free(ids);
    _check(problem);
  }

  static const _any = 0xffffffff;

  int playNext(Item item) => sotto_play_next(_open, item.kind.index, item.id);
  int playLast(Item item) => sotto_play_last(_open, item.kind.index, item.id);
  void setPlaying(bool playing) => sotto_set_playing(_open, playing ? 1 : 0);
  void next() => sotto_next(_open);

  /// Goes back to the previous track, or to the start of this one when more than 4 seconds of it were heard.
  void previous() => sotto_previous(_open);
  void seek(Duration position) => sotto_seek(_open, position.inMilliseconds.clamp(0, _any));
  void setRepeat(Repeat repeat) => sotto_set_repeat(_open, repeat.index);

  /// Shuffles what comes next. Turning it off restores the original order.
  void setShuffle(bool shuffle) => sotto_set_shuffle(_open, shuffle ? 1 : 0);

  PlayerState get player {
    final o = _out<sotto_player>();
    sotto_get_player(_open, o);
    final t = o.ref;
    return PlayerState(
      playing: t.playing != 0,
      waiting: t.waiting != 0,
      track: t.track,
      entry: t.entry,
      length: Duration(milliseconds: t.length),
      positionThen: t.position,
      at: t.at,
      volume: t.volume,
      muted: t.muted != 0,
      repeat: Repeat.values[t.repeat],
      shuffle: t.shuffle != 0,
      canNext: t.can_next != 0,
      canPrevious: t.can_previous != 0,
      from: Item(Kind.values[t.from_kind], t.from),
    );
  }

  /// The playing position now. A [PlayerState] stays valid until [EventType.player] or [EventType.track], so do not read [player] again only for this.
  static Duration positionOf(PlayerState p) {
    final ms = p.positionThen + (p.playing && !p.waiting ? sotto_now() - p.at : 0);
    return Duration(microseconds: (ms.clamp(0, p.length.inMilliseconds) * 1000).round());
  }

  Queue get queue {
    final q = sotto_get_queue(_open);
    if (q == nullptr) throw const SottoException(Problem.noMemory);
    final t = q.ref;
    final queue = Queue._(
      Rows._(this, _readTracks, Uint32List.fromList(t.tracks.asTypedList(t.count)), Uint8List(1)..[0] = Kind.track.index),
      Uint32List.fromList(t.entries.asTypedList(t.count)),
      t.current,
    );
    sotto_free_queue(q);
    return queue;
  }

  void queueGo(int entry) => sotto_queue_go(_open, entry);
  int queueRemove(int entry) => sotto_queue_remove(_open, entry);

  /// Moves an entry in front of the entry [before]. 0 moves it to the end.
  int queueMove(int entry, int before) => sotto_queue_move(_open, entry, before);

  /// Removes everything that comes next.
  int queueClear() => sotto_queue_clear(_open);

  // ---- Sound ----

  List<Output> get outputs => [for (var i = 0, n = sotto_output_count(_open); i < n; i++) ?_output(i)];

  /// The output in use.
  Output? get output => _output(_any);
  Output? _output(int index) {
    final o = _out<sotto_output>();
    if (sotto_get_output(_open, index, o) != 0) return null;
    final t = o.ref;
    return (
      id: textAt(t.id),
      name: textAt(t.name),
      inUse: t.in_use != 0,
      present: t.present != 0,
      isDefault: t.is_default != 0,
      canDirect: t.can_direct != 0,
      rate: t.rate,
      bits: t.bits,
      type: OutputType.values[t.type],
    );
  }

  void useOutput(String id) => _check(using((a) => sotto_use_output(_open, a.text(id))));

  /// Chooses how DSD files are sent to an output. '' is the output that the system uses now. The setting is stored for each output.
  ///
  /// [Dsd.dop] also needs [Sound.direct] and a converter that understands DoP. Any other converter plays quiet noise instead of music, and no
  /// system can detect that, so ask the user first. Throws [Problem.notSupported] where DoP can never work, as on phones.
  void setDsd(String output, Dsd how) => _check(using((a) => sotto_set_dsd(_open, a.text(output), how.index)));
  Dsd dsd(String output) => Dsd.values[using((a) => sotto_get_dsd(_open, a.text(output)))];

  /// From 0 to 1. Volume, mute and equaliser are stored for each output.
  void setVolume(double volume) => sotto_set_volume(_open, volume);
  void setMuted(bool muted) => sotto_set_muted(_open, muted ? 1 : 0);

  /// The gain of ten bands from -12 to 12 dB: 31, 62, 125, 250, 500 Hz, 1, 2, 4, 8 and 16 kHz. When all are 0 the equaliser is off and does not touch
  /// the samples.
  List<double> get equaliser {
    sotto_get_equaliser(_open, _out());
    return Float32List.fromList(_out<Float>().asTypedList(10));
  }

  set equaliser(List<double> db) {
    if (db.length != 10) throw ArgumentError.value(db, 'db', 'has not ten bands');
    _out<Float>().asTypedList(10).setAll(0, db);
    sotto_set_equaliser(_open, _out());
  }

  Sound get sound {
    final o = _out<sotto_sound>();
    sotto_get_sound(_open, o);
    final t = o.ref;
    return (
      sameVolume: t.same_volume != 0,
      crossfade: Duration(milliseconds: t.crossfade),
      quality: t.quality,
      qualityMobile: t.quality_mobile,
      direct: t.direct != 0,
    );
  }

  set sound(Sound sound) {
    final o = _out<sotto_sound>();
    o.ref
      ..same_volume = sound.sameVolume ? 1 : 0
      ..crossfade = sound.crossfade.inMilliseconds
      ..quality = sound.quality
      ..quality_mobile = sound.qualityMobile
      ..direct = sound.direct ? 1 : 0;
    sotto_set_sound(_open, o);
  }

  SoundPath get path {
    final o = _out<sotto_path>();
    sotto_get_path(_open, o);
    final t = o.ref;
    return (
      file: _format(t.file),
      rate: t.rate,
      bits: t.bits,
      channels: t.channels,
      steps: {
        for (final step in PathStep.values)
          if (t.steps & 1 << step.index != 0) step,
      },
      exact: t.exact != 0,
    );
  }

  // ---- Pictures and lyrics. null means that it is not ready yet and an event will follow. A SottoException means that there is none ----

  /// A cover as a square of [side] physical pixels. After null, ask again at [EventType.picture]. The latest requests are served first.
  Picture? cover(int cover, int side) {
    final o = _out<sotto_picture>();
    if (!_ready(sotto_get_cover(_open, cover, side, o))) return null;
    return Picture(o.ref.width, o.ref.height, o.ref.rgba, o.ref.held);
  }

  /// The path of the cover as an image file, for a lock screen.
  String? coverFile(int cover, int side) {
    final o = _out<Pointer<Char>>();
    return _ready(sotto_cover_file(_open, cover, side, o)) ? textAt(o.value) : null;
  }

  /// The colours of a page with this cover. Cover 0 gives neutral colours, which are always ready.
  Look? look(int cover, {required bool light}) => using((a) {
    final o = a<sotto_look>();
    if (!_ready(sotto_get_look(_open, cover, light ? 1 : 0, o))) return null;
    final t = o.ref;
    return Look(
      fill: t.fill,
      line: t.line,
      text: t.text,
      onFill: t.on_fill,
      opacity: t.opacity,
      backdrop: Uint8List.fromList((o.cast<Uint8>() + (sizeOf<sotto_look>() - _backdrop)).asTypedList(_backdrop)),
    );
  });
  static const _backdrop = Look.side * Look.side * 4;

  /// The lyrics of a track. After null, ask again at [EventType.lyrics].
  Lyrics? lyrics(int track) {
    final o = _out<sotto_lyrics>();
    if (!_ready(sotto_get_lyrics(_open, track, o))) return null;
    final t = o.ref, n = t.count;
    return (
      lines: [for (var i = 0; i < n; i++) textAt(t.lines[i])],
      times: t.timed == 0 ? null : [for (var i = 0; i < n; i++) Duration(milliseconds: t.times[i])],
    );
  }

  static bool _ready(int answer) => answer < 0 ? throw SottoException(Problem.of(answer)) : answer > 0;
  static void _check(int problem) => problem == 0 ? null : throw SottoException(Problem.of(problem));

  // ---- Rows ----

  /// The text of a row. C keeps a string at the same address while the source is in use, so each one is decoded once and cached.
  String _text(Pointer<Char> p) => _texts[p.address] ??= textAt(p);

  static Format _format(sotto_format f) =>
      (codec: Codec.values[f.codec], rate: f.rate, bits: f.bits, channels: f.channels, kbps: f.kbps, lossless: f.lossless != 0);

  static const _each = 32; // rows read in one call; 32 of any kind fit in half of _room

  /// Copies the ids to the second half of [_room], and returns their place. The rows are written to the first half.
  Pointer<Uint32> _ask(Uint32List ids, int from, int count) {
    if (_texts.length > 20000) _texts.clear();
    final to = (_room + 4096).cast<Uint32>();
    for (var i = 0; i < count; i++) {
      to[i] = ids[from + i];
    }
    return to;
  }

  static List<Track> _readTracks(Sotto s, Uint32List ids, Uint8List kinds, int from, int count) {
    final o = s._out<sotto_track>();
    sotto_get_tracks(s._open, s._ask(ids, from, count), count, o);
    return List.generate(count, (i) {
      final t = o[i];
      return Track(
        t.id,
        album: t.album,
        artist: t.artist,
        cover: t.cover,
        title: s._text(t.title),
        artistName: s._text(t.artist_name),
        albumTitle: s._text(t.album_title),
        length: Duration(milliseconds: t.length),
        disc: t.disc,
        number: t.number,
        year: t.year,
        plays: t.plays,
        liked: t.liked != 0,
        here: t.here != 0,
        gone: t.gone != 0,
        format: _format(t.format),
      );
    }, growable: false);
  }

  static List<Album> _readAlbums(Sotto s, Uint32List ids, Uint8List kinds, int from, int count) {
    final o = s._out<sotto_album>();
    sotto_get_albums(s._open, s._ask(ids, from, count), count, o);
    return List.generate(count, (i) {
      final t = o[i];
      return Album(
        t.id,
        artist: t.artist,
        cover: t.cover,
        title: s._text(t.title),
        artistName: s._text(t.artist_name),
        genre: s._text(t.genre),
        label: s._text(t.label),
        year: t.year,
        tracks: t.tracks,
        discs: t.discs,
        severalArtists: t.several_artists != 0,
        length: Duration(milliseconds: t.length),
        added: _date(t.added),
        liked: t.liked != 0,
        here: t.here != 0,
        format: _format(t.format),
      );
    }, growable: false);
  }

  static List<Artist> _readArtists(Sotto s, Uint32List ids, Uint8List kinds, int from, int count) {
    final o = s._out<sotto_artist>();
    sotto_get_artists(s._open, s._ask(ids, from, count), count, o);
    return List.generate(count, (i) {
      final t = o[i];
      return Artist(t.id, cover: t.cover, name: s._text(t.name), genres: s._text(t.genres), albums: t.albums, tracks: t.tracks);
    }, growable: false);
  }

  static List<Playlist> _readPlaylists(Sotto s, Uint32List ids, Uint8List kinds, int from, int count) {
    final o = s._out<sotto_playlist>();
    sotto_get_playlists(s._open, s._ask(ids, from, count), count, o);
    return List.generate(count, (i) {
      final t = o[i];
      return Playlist(
        t.id,
        title: s._text(t.title),
        tracks: t.tracks,
        length: Duration(milliseconds: t.length),
        covers: [for (var k = 0; k < t.covers; k++) t.cover[k]],
        canEdit: t.can_edit != 0,
      );
    }, growable: false);
  }

  static List<Tile> _readTiles(Sotto s, Uint32List ids, Uint8List kinds, int from, int count) {
    final o = s._out<sotto_tile>();
    sotto_get_tiles(s._open, kinds[0], s._ask(ids, from, count), count, o);
    return List.generate(count, (i) {
      final t = o[i];
      return Tile(Kind.values[t.kind], t.id, name: s._text(t.name), albums: t.albums, cover: t.cover);
    }, growable: false);
  }

  static DateTime _date(int seconds) => DateTime.fromMillisecondsSinceEpoch(seconds * 1000);

  static List<Row> _readRows(Sotto s, Uint32List ids, Uint8List kinds, int from, int count) {
    final o = s._out<sotto_row>(), asked = s._ask(ids, from, count), of = (asked + count).cast<Uint8>();
    for (var i = 0; i < count; i++) {
      of[i] = kinds.length == 1 ? kinds[0] : kinds[from + i];
    }
    sotto_get_rows(s._open, of, asked, count, o);
    return List.generate(count, (i) {
      final t = o[i];
      return Row(
        Kind.values[t.kind],
        t.id,
        cover: t.cover,
        count: t.count,
        severalArtists: t.several_artists != 0,
        title: s._text(t.title),
        subtitle: s._text(t.subtitle),
        played: t.played == 0 ? null : _date(t.played),
      );
    }, growable: false);
  }
}

/// Sends the buttons of the lock screen and of a headset to [s] until it is closed. For lib/flutter.dart.
void showOnLockScreen(Sotto s) => sotto_dart_show(s._native);

/// A number that changes when the picture of the cover changes. For lib/flutter.dart.
int pictureOf(Sotto s, int cover) => s._pictures[cover] ?? s._picture;

/// Reads [count] rows from C, from index [from]. [kinds] has one entry for each id, or a single one for all.
typedef _Read<T> = List<T> Function(Sotto s, Uint32List ids, Uint8List kinds, int from, int count);

/// The rows of a list, in the order they had when the list was requested.
///
/// The list itself holds only ids. A row is read when it is accessed, together with its neighbours, and read again after something has changed. So a
/// row is always up to date, and [Item.exists] is false when it is gone. New rows do not appear: request a new list at [EventType.library].
///
/// After [EventType.source] or [Sotto.close], accessing a row that is no longer in memory throws a [StateError].
final class Rows<T extends Item> extends ListBase<T> {
  Rows._(this._sotto, this._read, this._ids, this._kinds) : _source = _sotto._sources;
  final Sotto _sotto;
  final _Read<T> _read;
  final Uint32List _ids;
  final Uint8List _kinds;
  final int _source;

  static const _kept = 8; // pages in memory, of Sotto._each rows each
  final _pages = List<_Page<T>?>.filled(_kept, null);

  late final List<int> ids = _ids.asUnmodifiableView();

  @override
  int get length => _ids.length;
  @override
  T operator [](int index) {
    RangeError.checkValidIndex(index, this, null, _ids.length);
    final number = index ~/ Sotto._each;
    var page = _pages[number % _kept];
    if (page == null || page.number != number || page.changes != _sotto._changes) {
      _checkSource();
      final from = number * Sotto._each, left = _ids.length - from;
      page = _Page(number, _sotto._changes, _read(_sotto, _ids, _kinds, from, left < Sotto._each ? left : Sotto._each));
      _pages[number % _kept] = page;
    }
    return page.rows[index % Sotto._each];
  }

  void _checkSource() {
    if (_source != _sotto._sources) throw StateError('This list is of a source that is no longer in use');
  }

  @override
  set length(int _) => throw UnsupportedError('A list of the library cannot be changed');
  @override
  void operator []=(int index, T value) => throw UnsupportedError('A list of the library cannot be changed');
}

final class _Page<T> {
  _Page(this.number, this.changes, this.rows);
  final int number, changes;
  final List<T> rows;
}

/// What a search found, the best matches first.
final class Results {
  Results._(this.best, this.tracks, this.albums, this.artists, this.playlists, this.matches, this.lyrics, this.lines);

  /// The best match of all, or [Item.nothing] when nothing stands out.
  final Item best;
  final Rows<Track> tracks;
  final Rows<Album> albums;
  final Rows<Artist> artists;
  final Rows<Playlist> playlists;

  /// For each of [playlists], how many of [tracks] it holds. 0: it was found by its title.
  final List<int> matches;

  /// Tracks that match only in their lyrics, and in [lines] the matching line of each: its number, the line itself, and when it begins (null: not known).
  final Rows<Track> lyrics;
  final List<({int index, String text, Duration? time})> lines;
}

/// The queue in playing order, with past tracks first. Entries have numbers of their own, because a track can be in the queue twice.
///
/// Right after more than 512 tracks were shuffled, the queue may be incomplete and end 64 or more tracks after [current]. The part that is there does
/// not change. [EventType.queue] follows once the queue is complete: read it again then.
final class Queue {
  Queue._(this.tracks, this.entries, this.current);
  final Rows<Track> tracks;
  final List<int> entries;

  /// The index of the current entry, or the length of the queue when there is none.
  final int current;
}
