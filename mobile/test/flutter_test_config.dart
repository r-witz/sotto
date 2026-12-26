import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';

/// Runs around every test file: without this the pictures would show boxes instead of letters.
Future<void> testExecutable(FutureOr<void> Function() testMain) async {
  TestWidgetsFlutterBinding.ensureInitialized();
  await (FontLoader('Inter')..addFont(rootBundle.load('assets/shared/fonts/InterVariable.ttf'))).load();
  await testMain();
}
