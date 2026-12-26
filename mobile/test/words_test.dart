import 'package:flutter_test/flutter_test.dart';
import 'package:sotto_app/music/words.dart';

void main() {
  test('times', () {
    expect(timeOf(const Duration(seconds: 61)), '1:01');
    expect(timeOf(const Duration(hours: 1, minutes: 2, seconds: 3)), '1:02:03');
    expect(timeLeftOf(const Duration(seconds: 283)), '−4:43');
  });
}
