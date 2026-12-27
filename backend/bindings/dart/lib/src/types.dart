// The values that the library returns: rows, states, events and pictures, and the enums of sotto.h.
import 'dart:ffi';
import 'dart:typed_data';

import 'native.dart';

// The enums list their values in the order of sotto.h. test/layout_test.dart compares them.

/// Why something did not work.
enum Problem {
  ok,
  badArgument,
  noMemory,

  /// The disk is full. Changes stay in memory only until there is room.
  noSpace,
  notFound,

  /// The system refuses access to a file or folder.
  notAllowed,

  /// The file is damaged or has an unknown format.
  badFile,
  noConnection,

  /// The server refused the name, the password or the token.
  signIn,

  /// The server gave an unexpected answer.
  server,
  noOutput,

  /// Another copy of the app has this data folder open.
  inUse,
  notSupported,

  /// The system does not trust the certificate of the server.
  notTrusted;

  static Problem of(int number) => values[-number];
}

/// Thrown when a call fails. [problem] says why.
final class SottoException implements Exception {
  const SottoException(this.problem);
  final Problem problem;
  @override
  String toString() => 'SottoException: ${problem.name}';
}

enum Kind {
  nothing,
  track,
  album,
  artist,
  playlist,

  /// A family of genres, for the tiles of a search page.
  genre,

  /// The id is the first year, for example 1990. 1 stands for everything before 1970.
  decade,
  everything,
  mixed,
}

enum EventType {
  none,

  /// Another source is in use, or none, or the same one was opened again. Every id and list is invalid now: start again.
  source,

  /// See [Sotto.signInState].
  signIn,

  /// Lists may have changed. Request those on screen again.
  library,

  /// See [Sotto.scanState]. Comes at most a few times a second.
  scan,

  /// Another track is playing, or none (id 0).
  track,

  /// [Sotto.player] has changed.
  player,
  queue,
  outputs,
  likes,
  playlists,

  /// Pins, recently played or the sections of the home page.
  home,

  /// A requested picture is ready. The id is that of the cover.
  picture,
  lyrics,
  downloads,

  /// A track could not be played, and playback went on with the next one. With [Kind.nothing], saving or opening a source failed.
  problem,

  /// A cover has a new picture but keeps its id. Draw it again, and request its [Look] again. Id 0 stands for all covers.
  covers,
}

enum SourceType { none, local, navidrome, jellyfin, plex, hifi }

enum Sort {
  /// Tracks of an album or playlist in their own order, albums of an artist newest first. Everything else as [added].
  own,

  /// Newest first. Tracks of an album stay together.
  added,
  name,
  artist,
  year,

  /// Artists with the most albums first.
  count,
}

enum Filter {
  none,

  /// On this device.
  here,

  /// More than 16 bits and 48 kHz, or DSD.
  hires,

  /// Tracks that belong to no album, which the albums of an artist do not show.
  alone,
}

enum Section { added, playlists, unplayed, forgotten, artists }

enum Codec { unknown, pcm, flac, alac, wavpack, ape, dsd, mp3, aac, vorbis, opus, wma, other }

enum Repeat { off, all, one }

/// What happens to the sound between the file and the speaker.
enum PathStep {
  lossy,
  converted,
  volume,
  sameVolume,
  equaliser,
  crossfade,
  resampled,
  channels,
  fewerBits,
  mixer,
  damaged,

  /// Sotto changed nothing, but cannot tell whether the output does.
  notKnown,

  /// DSD is sent unchanged, packed as DoP. This is the only step that is allowed when the path is exact.
  dop,

  /// DSD was converted to PCM, because [Dsd.dop] is off for this output or because of the other steps.
  fromDsd,

  /// Set together with [fromDsd] when [Dsd.dop] is on but the output did not accept this file as DoP.
  dsdRefused,
}

/// How DSD files are played. [convert] turns them into PCM. [dop] sends them unchanged, packed as DoP, as long as nothing else changes the sound.
enum Dsd { convert, dop }

/// Something that happened. Events of the same type may be merged into one, whose [id] is then 0 for "several".
final class Event {
  const Event(this.type, this.kind, this.id, this.problem);
  final EventType type;
  final Kind kind;
  final int id;
  final Problem problem;

  bool isAbout(int id) => this.id == id || this.id == 0;
  @override
  String toString() => 'Event(${type.name}, ${kind.name} $id, ${problem.name})';
}

/// Something to play, like, pin or list: a kind and an id. Two items are equal when both are the same, whatever their other fields say.
final class Item {
  const Item(this.kind, this.id);
  final Kind kind;
  final int id;

  static const nothing = Item(Kind.nothing, 0);
  static const everything = Item(Kind.everything, 0);

  /// The playlist of liked tracks. It always exists and cannot be renamed or deleted. Its title is '', because the app names it.
  static const liked = Item(Kind.playlist, 1);

  /// False for the row of something that is gone.
  bool get exists => id != 0 || kind == Kind.everything;

  @override
  bool operator ==(Object other) => other is Item && other.kind == kind && other.id == id;
  @override
  int get hashCode => id * 16 + kind.index;
  @override
  String toString() => '${kind.name} $id';
}

typedef Format = ({Codec codec, int rate, int bits, int channels, int kbps, bool lossless});

final class Track extends Item {
  const Track(
    int id, {
    required this.album,
    required this.artist,
    required this.cover,
    required this.title,
    required this.artistName,
    required this.albumTitle,
    required this.length,
    required this.disc,
    required this.number,
    required this.year,
    required this.plays,
    required this.liked,
    required this.here,
    required this.gone,
    required this.format,
  }) : super(Kind.track, id);

  /// Ids. A [cover] of 0 means that there is none.
  final int album, artist, cover;

  /// Never empty. A track without a title has the name of its file.
  final String title;

  /// As written in the tags, for example 'A feat. B'.
  final String artistName;

  /// '' when the track belongs to no album.
  final String albumTitle;
  final Duration length;

  /// 0 when unknown.
  final int disc, number, year;
  final int plays;
  final bool liked;

  /// Whether the file is on this device.
  final bool here;

  /// The file is missing. The track is kept because it is liked, in a playlist or in the queue.
  final bool gone;
  final Format format;
}

final class Album extends Item {
  const Album(
    int id, {
    required this.artist,
    required this.cover,
    required this.title,
    required this.artistName,
    required this.genre,
    required this.label,
    required this.year,
    required this.tracks,
    required this.discs,
    required this.severalArtists,
    required this.length,
    required this.added,
    required this.liked,
    required this.here,
    required this.format,
  }) : super(Kind.album, id);

  /// Ids. Without an artist, [artist] is 0 and [artistName] is '': see [severalArtists].
  final int artist, cover;
  final String title, artistName;

  /// It is by several artists, and the app writes 'Various artists'. If this is false and [artist] is 0, no artist is known.
  final bool severalArtists;

  /// The first genre as written in the files, or ''.
  final String genre;
  final String label;
  final int year, tracks, discs;
  final Duration length;
  final DateTime added;
  final bool liked, here;

  /// The format of most of its tracks.
  final Format format;
}

final class Artist extends Item {
  const Artist(int id, {required this.cover, required this.name, required this.genres, required this.albums, required this.tracks}) : super(Kind.artist, id);
  final int cover;
  final String name;

  /// For example 'Slowcore, Americana'.
  final String genres;
  final int albums, tracks;
}

final class Playlist extends Item {
  const Playlist(int id, {required this.title, required this.tracks, required this.length, required this.covers, required this.canEdit})
    : super(Kind.playlist, id);

  /// '' for the liked tracks, which the app names itself.
  final String title;
  final int tracks;
  final Duration length;

  /// At most six different covers, in the order of the tracks.
  final List<int> covers;
  final bool canEdit;
}

/// A genre or a decade.
final class Tile extends Item {
  const Tile(super.kind, super.id, {required this.name, required this.albums, required this.cover});

  /// In English, for example '1990s', or '' for the time before 1970. The id of a genre is the same in every library, so an app can translate it.
  final String name;
  final int albums, cover;
}

/// The beginning of a letter or a year in a list: the first item it stands for, and
/// - by name or artist: the first letter as a capital, as a Unicode character, with '#' for digits and signs
/// - by year or date added: the year
/// - by count: the number of albums
///
/// 0 stands for none of these, such as an unknown year or a Chinese name.
typedef Mark = ({int index, int value});

/// A row of any kind, for lists that mix kinds.
final class Row extends Item {
  const Row(
    super.kind,
    super.id, {
    required this.cover,
    required this.count,
    required this.severalArtists,
    required this.title,
    required this.subtitle,
    required this.played,
  });
  final int cover;

  /// The number of albums of an artist, genre or decade, or of tracks in an album or playlist. 0 for a track.
  final int count;

  /// For an album, as [Album.severalArtists].
  final bool severalArtists;

  /// '' for the liked tracks and for the time before 1970, which the app names itself.
  final String title;

  /// The artist of a track or an album, otherwise ''.
  final String subtitle;

  /// When it was last played from, for what is in [Sotto.recent]. null when that is not known.
  final DateTime? played;
}

typedef Source = ({
  SourceType type,

  /// The name of the server. For local files, name and address are ''.
  String name,
  String address,
  String user,
  bool canDownload,
  bool canChooseQuality,

  /// The server has liked albums: show the heart on them. The list of all albums then holds only liked ones.
  bool savesAlbums,

  /// Whether the last request to the server was answered.
  bool connected,
});

typedef ScanState = ({bool running, int done, int total, int added, int changed, int removed, int unreadable, Problem problem});

/// The code to enter, and the link to the page for it. Both are '' when no code is needed.
typedef SignInState = ({SourceType type, bool running, Problem problem, String code, String link});

typedef DownloadState = ({int tracks, int done, int bytes, int bytesDone, bool running, Problem problem, bool waiting});

final class PlayerState {
  const PlayerState({
    required this.playing,
    required this.waiting,
    required this.track,
    required this.entry,
    required this.length,
    required this.positionThen,
    required this.at,
    required this.volume,
    required this.muted,
    required this.repeat,
    required this.shuffle,
    required this.canNext,
    required this.canPrevious,
    required this.from,
  });

  /// Whether the play button shows "pause".
  final bool playing;

  /// Waiting for data from a server.
  final bool waiting;

  /// The id of the track and the number of its queue entry. 0 when nothing plays.
  final int track, entry;
  final Duration length;

  /// The position in milliseconds at the time [at], on the library's own clock. Use [Sotto.positionOf] for the position now.
  final double positionThen, at;

  /// The volume of the output in use, from 0 to 1 as a slider shows it.
  final double volume;
  final bool muted, shuffle, canNext, canPrevious;
  final Repeat repeat;

  /// Where playback was started from.
  final Item from;
}

/// [other]: not known, which it always is outside Linux. [builtIn]: a sound card in the computer. [screen]: over HDMI or DisplayPort.
enum OutputType { other, builtIn, usb, bluetooth, screen }

typedef Output = ({
  /// '' stands for the output that the system chooses.
  String id,
  String name,
  bool inUse,
  bool present,
  bool isDefault,

  /// The output can take the samples of the file unchanged, without the system's mixer.
  bool canDirect,

  /// The highest rate and number of bits it accepts. 0 when unknown.
  int rate,
  int bits,

  OutputType type,
});

/// Settings for all outputs. The quality is the maximum kbps for streaming, or 0 for the original file. qualityMobile applies on a metered connection.
typedef Sound = ({bool sameVolume, Duration crossfade, int quality, int qualityMobile, bool direct});

/// How the sound of the current track reaches the output. When exact is true, every sample arrives as it is in the file. Otherwise the steps say why not.
typedef SoundPath = ({Format file, int rate, int bits, int channels, Set<PathStep> steps, bool exact});

/// The colours of a page as 0xRRGGBB, and the picture behind it: RGBA, [Look.side] pixels square, to be drawn enlarged at [opacity].
final class Look {
  const Look({required this.fill, required this.line, required this.text, required this.onFill, required this.opacity, required this.backdrop});
  static const side = 96;
  final int fill, line, text, onFill;
  final double opacity;
  final Uint8List backdrop;
}

/// The lines, and the time at which each begins. The times are null when they are unknown.
typedef Lyrics = ({List<String> lines, List<Duration>? times});

/// The pixels of a cover: opaque RGBA in memory of the library. [free] returns it at once. Otherwise that happens when the picture is garbage collected.
final class Picture implements Finalizable {
  Picture(this.width, this.height, Pointer<Uint8> pixels, this._held) : _pixels = pixels {
    _free.attach(this, _held, detach: this, externalSize: width * height * 4);
  }
  static final _free = NativeFinalizer(Native.addressOf(sotto_dart_free_picture));
  final int width, height;
  final Pointer<Uint8> _pixels;
  Pointer<Void> _held;

  /// Calls [use] with the pixels. They are not valid after it returns.
  T read<T>(T Function(Uint8List rgba) use) {
    if (_held == nullptr) throw StateError('This picture was freed');
    return use(_pixels.asTypedList(width * height * 4));
  }

  void free() {
    if (_held == nullptr) return;
    _free.detach(this);
    sotto_dart_free_picture(_held);
    _held = nullptr;
  }
}
