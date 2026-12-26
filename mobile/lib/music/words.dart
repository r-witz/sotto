import 'package:sotto/sotto.dart' as sotto;

import '../shared/format.dart';
import '../shared/texts.dart';

// How the values of the library are written.

String timeOf(Duration time) => Format.time(time.inMilliseconds);
String timeLeftOf(Duration time) => Format.timeLeft(time.inMilliseconds);
String lengthOf(Duration length) => Format.length(length.inMilliseconds);

String _codec(sotto.Codec codec) => switch (codec) {
  sotto.Codec.pcm => Texts.formatPcm,
  sotto.Codec.flac => Texts.formatFlac,
  sotto.Codec.alac => Texts.formatAlac,
  sotto.Codec.wavpack => Texts.formatWavpack,
  sotto.Codec.ape => Texts.formatApe,
  sotto.Codec.dsd => Texts.formatDsd,
  sotto.Codec.mp3 => Texts.formatMp3,
  sotto.Codec.aac => Texts.formatAac,
  sotto.Codec.vorbis => Texts.formatVorbis,
  sotto.Codec.opus => Texts.formatOpus,
  sotto.Codec.wma => Texts.formatWma,
  sotto.Codec.unknown || sotto.Codec.other => Texts.formatOther,
};

/// FLAC 24/96 or MP3 320. '' when it is not known.
String qualityOf(sotto.Format f) =>
    f.codec == sotto.Codec.unknown ? '' : Format.quality(_codec(f.codec), bits: f.lossless ? f.bits : 0, rate: f.rate, kbps: f.kbps);

/// FLAC, 24-bit, 96 kHz or MP3, 320 kbps. '' when it is not known.
String longQualityOf(sotto.Format f) =>
    f.codec == sotto.Codec.unknown ? '' : Format.qualityLong(_codec(f.codec), bits: f.lossless ? f.bits : 0, rate: f.rate, kbps: f.kbps);

/// Not every file names its artist, and an album by several artists has none of its own.
String _by(String artist, {required bool several}) => artist.isNotEmpty ? artist : (several ? Texts.unknownVariousArtists : Texts.unknownArtist);

extension AlbumWords on sotto.Album {
  String get by => _by(artistName, several: severalArtists);

  /// Year, genre, tracks, discs and length, without those that are unknown.
  String get facts =>
      [if (year > 0) '$year', if (genre.isNotEmpty) genre, Texts.countTracks(tracks), if (discs > 1) Texts.countDiscs(discs), lengthOf(length)].join(', ');
}

extension TrackWords on sotto.Track {
  String get by => _by(artistName, several: false);
}

extension TileWords on sotto.Tile {
  String get title => name.isEmpty ? Texts.searchBeforeNineteenSeventy : name;
}

extension PlaylistWords on sotto.Playlist {
  String get name => id == sotto.Item.liked.id ? Texts.playlistLiked : title;
}

extension RowWords on sotto.Row {
  /// The liked tracks have no title in the library.
  String get name => this == sotto.Item.liked ? Texts.playlistLiked : title;

  /// The artist of an album or a track. For everything else, what it is.
  String get about => switch (kind) {
    sotto.Kind.artist => Texts.kindArtist,
    sotto.Kind.playlist => Texts.kindPlaylist,
    _ => _by(subtitle, several: severalArtists),
  };

  /// What a screen reader says for it.
  String get spoken => switch (kind) {
    sotto.Kind.artist => Texts.spokenArtist(name),
    sotto.Kind.playlist => Texts.spokenPlaylist(name, Texts.countTracks(count)),
    _ => Texts.spokenAlbum(name, about),
  };
}

/// What time it is. Tests set it, so that their pictures do not depend on the hour.
DateTime Function() clock = DateTime.now;

/// When something was played, the less exact the longer ago. '' when it is not known.
String whenOf(DateTime? at, {required DateTime now}) {
  if (at == null) return '';
  final days = DateTime.utc(now.year, now.month, now.day).difference(DateTime.utc(at.year, at.month, at.day)).inDays;
  if (days <= 0) return at.hour < 12 ? Texts.whenThisMorning : (at.hour < 18 ? Texts.whenThisAfternoon : Texts.whenThisEvening);
  if (days == 1) return Texts.whenYesterday;
  if (days < 7) return _weekdays[at.weekday - 1];
  if (days < 14) return Texts.whenLastWeek;
  final month = monthNames[at.month - 1];
  return at.year == now.year ? month : Texts.monthInYear(month, '${at.year}');
}

const _weekdays = [
  Texts.weekdayMonday, Texts.weekdayTuesday, Texts.weekdayWednesday, Texts.weekdayThursday, //
  Texts.weekdayFriday, Texts.weekdaySaturday, Texts.weekdaySunday,
];
const monthNames = [
  Texts.monthJanuary, Texts.monthFebruary, Texts.monthMarch, Texts.monthApril, Texts.monthMay, Texts.monthJune, //
  Texts.monthJuly, Texts.monthAugust, Texts.monthSeptember, Texts.monthOctober, Texts.monthNovember, Texts.monthDecember,
];
