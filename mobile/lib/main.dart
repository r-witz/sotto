import 'package:flutter/widgets.dart';
import 'package:sotto/flutter.dart' show Phone;

import 'app/app.dart';
import 'app/back.dart';
import 'shared/texts.dart';

void main() {
  WidgetsFlutterBinding.ensureInitialized();
  runApp(
    SottoApp(
      back: Back(),
      open: () => Phone.open(channel: Texts.notificationChannel),
    ),
  );
}
