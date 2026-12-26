import 'dart:io';

import 'package:flutter/widgets.dart';
import 'package:sotto/sotto.dart';

import 'app/app.dart';
import 'app/back.dart';
import 'music/device.dart';

/// Starts the app in a window on Linux, for work on the interface without a phone: flutter run -d linux -t lib/main_lab.dart
///
/// SOTTO_DATA is the data folder. SOTTO_MUSIC adds a folder of music, SOTTO_THEME is dark or light, and SOTTO_SAFE, such as "50,22", is the space that the
/// clock and the gesture bar of a phone would take. SOTTO_TEXT makes the texts larger, SOTTO_CONTRAST=1 asks for more contrast. SOTTO_PICK is the folder that
/// the picker gives. LAB_CA is a certificate to trust, as that of a test server.
void main() {
  WidgetsFlutterBinding.ensureInitialized();
  if (Platform.environment['LAB_CA'] case final certificate?) HttpOverrides.global = _Trusting(certificate);
  final env = Platform.environment, safe = (env['SOTTO_SAFE'] ?? '0,0').split(',').map(double.parse).toList();
  final padding = EdgeInsets.only(top: safe[0], bottom: safe[1]);
  runApp(
    Builder(
      builder: (context) => MediaQuery(
        data: MediaQuery.of(context).copyWith(
          padding: padding,
          viewPadding: padding,
          textScaler: TextScaler.linear(double.parse(env['SOTTO_TEXT'] ?? '1')),
          highContrast: env['SOTTO_CONTRAST'] == '1',
        ),
        child: SottoApp(
          back: Back(),
          device: const _LabDevice(),
          open: () async {
            final sotto = Sotto.open(dataFolder: env['SOTTO_DATA']!);
            if (env['SOTTO_THEME'] case final theme?) sotto.setNote('theme', theme);
            if (env['SOTTO_MUSIC'] case final folder?) {
              sotto
                ..use(SourceType.local)
                ..addFolder(folder);
            }
            return sotto;
          },
        ),
      ),
    ),
  );
}

class _Trusting extends HttpOverrides {
  _Trusting(this.certificate);
  final String certificate;
  @override
  HttpClient createHttpClient(SecurityContext? context) =>
      super.createHttpClient(context ?? (SecurityContext(withTrustedRoots: true)..setTrustedCertificates(certificate)));
}

/// Linux has no picker of a phone.
class _LabDevice extends Device {
  const _LabDevice();
  @override
  Future<String?> pickFolder() async => Platform.environment['SOTTO_PICK'];
  @override
  Future<bool> open(String link) async {
    stdout.writeln('open $link');
    return true;
  }
}
