//! Where the app says what stops it, when it has no window to say it in.
//! Linux and macOS have the terminal. An app for Windows has none, so there it is in log.txt, in the folder of the library, and in a message.
#[cfg(windows)]
pub use windows_log::{fail, start};

#[cfg(not(windows))]
pub fn start(_folder: &std::path::Path) {}

/// Says what ends the app.
#[cfg(not(windows))]
pub fn fail(what: &str) {
    eprintln!("sotto: {what}");
}

#[cfg(windows)]
mod windows_log {
    use std::fs::File;
    use std::io::Write;
    use std::sync::Mutex;
    use std::time::Instant;
    use windows::Win32::UI::WindowsAndMessaging::{MB_ICONERROR, MB_OK, MessageBoxW};
    use windows::core::{HSTRING, PCWSTR};

    /// With the time of the start.
    struct Log(Mutex<File>, Instant);

    impl Log {
        fn write(&self, line: &str) {
            if let Ok(mut file) = self.0.lock() {
                let _ = writeln!(file, "{:9.3} s  {line}", self.1.elapsed().as_secs_f64());
            }
        }
    }

    impl log::Log for Log {
        fn enabled(&self, metadata: &log::Metadata) -> bool {
            metadata.level() <= log::Level::Warn
        }

        fn log(&self, record: &log::Record) {
            if self.enabled(record.metadata()) {
                self.write(&format!("{} {}: {}", record.level(), record.target(), record.args()));
            }
        }

        fn flush(&self) {}
    }

    /// Each start adds to the file, because a second start while the app runs must not empty it. A large file is replaced.
    pub fn start(folder: &std::path::Path) {
        let _ = std::fs::create_dir_all(folder);
        let path = folder.join("log.txt");
        if std::fs::metadata(&path).is_ok_and(|file| file.len() > 1_000_000) {
            let _ = std::fs::remove_file(&path);
        }
        let Ok(file) = File::options().create(true).append(true).open(path) else { return };
        let log: &'static Log = Box::leak(Box::new(Log(Mutex::new(file), Instant::now())));
        log.write(concat!("Sotto ", env!("CARGO_PKG_VERSION")));
        if log::set_logger(log).is_ok() {
            log::set_max_level(log::LevelFilter::Warn);
        }
        std::panic::set_hook(Box::new(|info| {
            log.write(&format!("{info}\n{}", std::backtrace::Backtrace::force_capture()));
            show(&format!("Sotto has to close, because something went wrong. The file log.txt in the folder of the library says what.\n\n{info}"));
        }));
    }

    pub fn fail(what: &str) {
        log::error!("{what}");
        show(what);
    }

    fn show(text: &str) {
        let (text, title) = (HSTRING::from(text), HSTRING::from("Sotto"));
        // SAFETY: both texts live until the user has closed the message.
        unsafe { MessageBoxW(None, PCWSTR(text.as_ptr()), PCWSTR(title.as_ptr()), MB_OK | MB_ICONERROR) };
    }
}
