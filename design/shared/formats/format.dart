import 'texts.dart';

String _two(int n) => n.toString().padLeft(2, '0');

/// How times, lengths and sound formats are written.
abstract final class Format {
  /// Milliseconds as 3:42 or 1:11:11.
  static String time(int ms) {
    final s = ms < 0 ? 0 : ms ~/ 1000;
    final hours = s ~/ 3600, minutes = s ~/ 60 % 60;
    return hours > 0 ? '$hours:${_two(minutes)}:${_two(s % 60)}' : '$minutes:${_two(s % 60)}';
  }

  static String timeLeft(int ms) => '−${time(ms)}';

  /// The length of an album or a queue: 42 min or 1 h 04.
  static String length(int ms) {
    final minutes = ms <= 0 ? 0 : (ms < 60000 ? 1 : (ms + 30000) ~/ 60000);
    return minutes < 60 ? Texts.formatMinutes(minutes) : Texts.formatHours('${minutes ~/ 60}', _two(minutes % 60));
  }

  static String decibels(int db) => Texts.formatDecibels('${db > 0 ? '+' : db < 0 ? '−' : ''}${db.abs()}');

  /// 44100 as 44.1.
  static String kilohertz(int rate) => rate % 1000 == 0 ? '${rate ~/ 1000}' : '${rate / 1000}';

  static String _dsd(String codec, int rate) => '$codec${(rate / 44100).round()}';

  /// FLAC 24/96, MP3 320 or DSD64.
  static String quality(String codec, {required int bits, required int rate, required int kbps}) {
    if (codec == 'DSD') return _dsd(codec, rate);
    if (bits > 0) return Texts.formatShort(codec, bits, kilohertz(rate));
    return kbps > 0 ? Texts.formatShortLossy(codec, kbps) : codec;
  }

  /// FLAC, 24-bit, 96 kHz or MP3, 320 kbps.
  static String qualityLong(String codec, {required int bits, required int rate, required int kbps}) {
    if (codec == 'DSD') return _dsd(codec, rate);
    if (bits > 0) return Texts.formatLong(codec, bits, kilohertz(rate));
    return kbps > 0 ? Texts.formatLongLossy(codec, kbps) : codec;
  }

  /// What is sent to the output: 24-bit, 96 kHz.
  static String bitsAndRate(int bits, int rate) => Texts.formatBitsAndRate(bits, kilohertz(rate));
}
