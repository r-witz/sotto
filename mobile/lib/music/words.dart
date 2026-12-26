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

extension AlbumWords on sotto.Album {
  /// An album by several artists has no artist of its own.
  String get by => artistName.isEmpty ? Texts.unknownVariousArtists : artistName;

  /// Year, genre, tracks, discs and length, without those that are unknown.
  String get facts =>
      [if (year > 0) '$year', if (genre.isNotEmpty) genre, Texts.countTracks(tracks), if (discs > 1) Texts.countDiscs(discs), lengthOf(length)].join(', ');
}

extension PlaylistWords on sotto.Playlist {
  String get name => id == sotto.Item.liked.id ? Texts.playlistLiked : title;
}
