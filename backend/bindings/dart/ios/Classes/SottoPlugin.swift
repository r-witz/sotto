// The iOS side of lib/flutter.dart, with the same calls as SottoPlugin.java on Android. The app needs "UIBackgroundModes: audio" in its Info.plist.
//
// This file has NEVER BEEN BUILT OR RUN, for lack of a Mac.
import AVFoundation
import Flutter
import MediaPlayer
import UIKit
import UniformTypeIdentifiers

public final class SottoPlugin: NSObject, FlutterPlugin, UIDocumentPickerDelegate {
    private enum Command: Int32 { case playing, next, previous, seek, metered, charging } // as in native/sotto_dart.h

    /// sotto_dart_command in libsotto_dart, which Dart has loaded by the time anything is shown.
    private static let send: (@convention(c) (Int32, Int64) -> Void)? = {
        guard let at = dlsym(UnsafeMutableRawPointer(bitPattern: -2), "sotto_dart_command") else { return nil }
        return unsafeBitCast(at, to: (@convention(c) (Int32, Int64) -> Void).self)
    }()
    private static func command(_ what: Command, _ value: Int64 = 0) { send?(what.rawValue, value) }

    public static func register(with registrar: FlutterPluginRegistrar) {
        let channel = FlutterMethodChannel(name: "app.sotto", binaryMessenger: registrar.messenger())
        registrar.addMethodCallDelegate(SottoPlugin(), channel: channel)
    }

    private var picking: FlutterResult?
    private var state: [String: Any] = [:]
    private var artwork: MPMediaItemArtwork?
    private var artworkPath: String?
    private var resume = false // continue after a call
    private var listening = false

    public func handle(_ call: FlutterMethodCall, result: @escaping FlutterResult) {
        switch call.method {
        case "prepare": result(prepare())
        case "opened": UIDevice.current.isBatteryMonitoringEnabled = true; charging(); result(nil)
        case "show": show(call.arguments as? [String: Any] ?? [:]); result(nil)
        case "hide": hide(); result(nil)
        case "pickFolder": pick(result)
        case "askForMusic": result(nil) // iOS gives no app the files of its music
        case "openLink":
            guard let link = call.arguments as? String, let url = URL(string: link) else { result(false); return }
            UIApplication.shared.open(url) { result($0) }
        default: result(FlutterMethodNotImplemented)
        }
    }

    private func prepare() -> [String: String] {
        openFolders()
        let files = FileManager.default
        let data = files.urls(for: .applicationSupportDirectory, in: .userDomainMask)[0].appendingPathComponent("sotto")
        let cache = files.urls(for: .cachesDirectory, in: .userDomainMask)[0].appendingPathComponent("sotto")
        return ["data": data.path, "cache": cache.path, "device": UIDevice.current.name]
    }

    // ---- Folders. A bookmark gives access to a chosen folder after a restart. Access lasts from startAccessing... to stopAccessing..., which is
    // never called here ----

    private static let key = "sotto folders"
    private func openFolders() {
        let bookmarks = UserDefaults.standard.array(forKey: Self.key) as? [Data] ?? []
        for bookmark in bookmarks {
            var old = false
            if let url = try? URL(resolvingBookmarkData: bookmark, bookmarkDataIsStale: &old) { _ = url.startAccessingSecurityScopedResource() }
        }
    }
    private func pick(_ result: @escaping FlutterResult) {
        guard picking == nil, let root = UIApplication.shared.connectedScenes.compactMap({ ($0 as? UIWindowScene)?.windows.first?.rootViewController }).first
        else { result(nil); return }
        picking = result
        let picker = UIDocumentPickerViewController(forOpeningContentTypes: [.folder])
        picker.delegate = self
        root.present(picker, animated: true)
    }
    public func documentPicker(_ controller: UIDocumentPickerViewController, didPickDocumentsAt urls: [URL]) {
        var path: String?
        if let url = urls.first, url.startAccessingSecurityScopedResource(), let bookmark = try? url.bookmarkData() {
            let all = UserDefaults.standard.array(forKey: Self.key) as? [Data] ?? []
            UserDefaults.standard.set(all + [bookmark], forKey: Self.key)
            path = url.path
        }
        picking?(path)
        picking = nil
    }
    public func documentPickerWasCancelled(_ controller: UIDocumentPickerViewController) {
        picking?(nil)
        picking = nil
    }

    // ---- The lock screen, control centre and headset ----

    private func show(_ now: [String: Any]) {
        state = now
        listen()
        let playing = now["playing"] as? Bool ?? false
        if playing {
            resume = false
            try? AVAudioSession.sharedInstance().setCategory(.playback)
            try? AVAudioSession.sharedInstance().setActive(true)
        }
        let path = now["cover"] as? String
        if path != artworkPath {
            artworkPath = path
            artwork = path.flatMap { UIImage(contentsOfFile: $0) }.map { image in MPMediaItemArtwork(boundsSize: image.size) { _ in image } }
        }
        var info: [String: Any] = [
            MPMediaItemPropertyTitle: now["title"] ?? "", MPMediaItemPropertyArtist: now["artist"] ?? "", MPMediaItemPropertyAlbumTitle: now["album"] ?? "",
            MPMediaItemPropertyPlaybackDuration: seconds("length"), MPNowPlayingInfoPropertyElapsedPlaybackTime: seconds("position"),
            MPNowPlayingInfoPropertyPlaybackRate: playing && !(now["waiting"] as? Bool ?? false) ? 1.0 : 0.0,
        ]
        info[MPMediaItemPropertyArtwork] = artwork
        MPNowPlayingInfoCenter.default().nowPlayingInfo = info
        let remote = MPRemoteCommandCenter.shared()
        remote.nextTrackCommand.isEnabled = now["canNext"] as? Bool ?? false
        remote.previousTrackCommand.isEnabled = now["canPrevious"] as? Bool ?? false
    }
    private func seconds(_ name: String) -> Double { Double((state[name] as? NSNumber)?.int64Value ?? 0) / 1000 }

    private func hide() {
        state = [:]
        MPNowPlayingInfoCenter.default().nowPlayingInfo = nil
        try? AVAudioSession.sharedInstance().setActive(false, options: .notifyOthersOnDeactivation)
    }

    private func listen() {
        if listening { return }
        listening = true
        let remote = MPRemoteCommandCenter.shared()
        func on(_ command: MPRemoteCommand, _ run: @escaping (MPRemoteCommandEvent) -> Void) {
            command.addTarget { event in run(event); return .success }
        }
        on(remote.playCommand) { _ in Self.command(.playing, 1) }
        on(remote.pauseCommand) { _ in Self.command(.playing, 0) }
        on(remote.togglePlayPauseCommand) { [weak self] _ in Self.command(.playing, self?.state["playing"] as? Bool == true ? 0 : 1) }
        on(remote.nextTrackCommand) { _ in Self.command(.next) }
        on(remote.previousTrackCommand) { _ in Self.command(.previous) }
        on(remote.changePlaybackPositionCommand) { event in
            if let to = event as? MPChangePlaybackPositionCommandEvent { Self.command(.seek, Int64(to.positionTime * 1000)) }
        }
        let center = NotificationCenter.default
        center.addObserver(self, selector: #selector(interrupted), name: AVAudioSession.interruptionNotification, object: nil)
        center.addObserver(self, selector: #selector(rerouted), name: AVAudioSession.routeChangeNotification, object: nil)
        center.addObserver(self, selector: #selector(charging), name: UIDevice.batteryStateDidChangeNotification, object: nil)
        center.addObserver(self, selector: #selector(charging), name: ProcessInfo.thermalStateDidChangeNotification, object: nil)
    }
    @objc private func interrupted(_ note: Notification) { // called on a system thread
        guard let kind = note.userInfo?[AVAudioSessionInterruptionTypeKey] as? UInt else { return }
        let options = AVAudioSession.InterruptionOptions(rawValue: note.userInfo?[AVAudioSessionInterruptionOptionKey] as? UInt ?? 0)
        DispatchQueue.main.async { [self] in
            if kind == AVAudioSession.InterruptionType.began.rawValue {
                resume = resume || state["playing"] as? Bool == true
                Self.command(.playing, 0)
            } else if resume {
                resume = false
                if options.contains(.shouldResume) { Self.command(.playing, 1) }
            }
        }
    }
    @objc private func rerouted(_ note: Notification) {
        let gone = AVAudioSession.RouteChangeReason.oldDeviceUnavailable.rawValue
        if note.userInfo?[AVAudioSessionRouteChangeReasonKey] as? UInt == gone { Self.command(.playing, 0) } // a headset was pulled out
    }
    /// The loudness of tracks is measured while the phone charges, but not while it is warm.
    @objc private func charging() { // may be called on a system thread
        DispatchQueue.main.async {
            let cool = ProcessInfo.processInfo.thermalState.rawValue < ProcessInfo.ThermalState.serious.rawValue
            Self.command(.charging, cool && UIDevice.current.batteryState != .unplugged ? 1 : 0)
        }
    }
}
