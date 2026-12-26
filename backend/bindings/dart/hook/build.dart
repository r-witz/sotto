// The build hook of the package: bundles the three libraries that tool/build.sh made for the target. FFmpeg stays a separate file, as its licence
// (LGPL) requires.
import 'dart:io';

import 'package:code_assets/code_assets.dart';
import 'package:hooks/hooks.dart';

void main(List<String> args) => build(args, (input, output) async {
  if (!input.config.buildCodeAssets) return;
  final code = input.config.code, os = code.targetOS;
  final simulator = os == OS.iOS && code.iOS.targetSdk == IOSSdk.iPhoneSimulator;
  final folder = input.packageRoot.resolve('native/out/${os.name}${simulator ? '-sim' : ''}-${code.targetArchitecture.name}/');
  if (!Directory.fromUri(folder).existsSync()) throw StateError('${folder.toFilePath()} is missing: run tool/build.sh');
  // These names match the @DefaultAsset libraries in lib/src.
  for (final (name, library) in [('sotto.dart', 'sotto'), ('native.dart', 'sotto_dart'), ('ffmpeg', 'aeffmpeg')]) {
    final file = folder.resolve(os.dylibFileName(library));
    output.dependencies.add(file);
    output.assets.code.add(CodeAsset(package: input.packageName, name: name, linkMode: DynamicLoadingBundled(), file: file));
  }
});
