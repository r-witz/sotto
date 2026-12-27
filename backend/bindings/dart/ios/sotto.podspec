# This pod has NEVER BEEN BUILT, for lack of a Mac.
Pod::Spec.new do |s|
  s.name = 'sotto'
  s.version = '0.1.1'
  s.summary = 'The Sotto backend: lock screen, interruptions and folders of iOS.'
  s.homepage = 'https://example.invalid'
  s.author = 'Sotto'
  s.source = { :path => '.' }
  s.source_files = 'Classes/**/*'
  s.dependency 'Flutter'
  s.platform = :ios, '14.0'
  s.swift_version = '5.0'
end
