//! The tokens of servers, kept in the keyring of the system: Secret Service on Linux, Keychain on macOS, Credential Manager on Windows.
//!
//! Not every Linux desktop has a keyring, so a token that finds no place there goes into the file that the library itself would use.
use sotto::Secrets;
use std::path::PathBuf;
use std::sync::mpsc;
use std::time::Duration;
use std::{fs, io, thread};

/// The library waits for the answer. The system may ask the user for a password meanwhile, but a keyring that hangs must not stop the app.
const PATIENCE: Duration = Duration::from_secs(60);

pub struct Keyring {
    /// The folder of the library.
    pub folder: PathBuf,
}

impl Keyring {
    fn file(&self, key: &str) -> PathBuf {
        self.folder.join(format!("login-{key}"))
    }
}

impl Secrets for Keyring {
    /// A file is always newer than what the keyring has, because it goes away as soon as the keyring takes the token.
    fn get(&self, key: &str) -> Option<String> {
        fs::read_to_string(self.file(key)).ok().or_else(|| {
            let key = key.to_owned();
            in_time(move || system::get(&key))
        })
    }

    fn set(&self, key: &str, value: Option<&str>) {
        let (name, secret) = (key.to_owned(), value.map(str::to_owned));
        let kept = in_time(move || system::set(&name, secret.as_deref())).is_some();
        let file = self.file(key);
        // When neither works, the next start asks to sign in again.
        let _ = match value {
            Some(value) if !kept => write_private(&file, value),
            _ => fs::remove_file(&file),
        };
    }
}

fn in_time<T: Send + 'static>(ask: impl FnOnce() -> Option<T> + Send + 'static) -> Option<T> {
    let (tell, answer) = mpsc::channel();
    thread::spawn(move || tell.send(ask()));
    answer.recv_timeout(PATIENCE).ok().flatten()
}

/// Writes a file that only its owner can read. On Windows and macOS the folder of the library is private already.
fn write_private(file: &PathBuf, text: &str) -> io::Result<()> {
    let _ = fs::remove_file(file);
    let mut options = fs::OpenOptions::new();
    options.write(true).create_new(true);
    #[cfg(unix)]
    std::os::unix::fs::OpenOptionsExt::mode(&mut options, 0o600);
    io::Write::write_all(&mut options.open(file)?, text.as_bytes())
}

#[cfg(target_os = "linux")]
mod system {
    use crate::app::APP_ID;
    use oo7::{Keyring, Result};

    fn attributes(key: &str) -> [(&'static str, &str); 2] {
        [("application", APP_ID), ("server", key)]
    }

    pub fn get(key: &str) -> Option<String> {
        let secret = gpui::block_on(async {
            let keyring = Keyring::new().await?;
            keyring.unlock().await?;
            let found = keyring.search_items(&attributes(key)).await?;
            Result::Ok(match found.first() {
                Some(item) => Some(item.secret().await?),
                None => None,
            })
        });
        String::from_utf8(secret.ok()??.to_vec()).ok()
    }

    pub fn set(key: &str, value: Option<&str>) -> Option<()> {
        let done = gpui::block_on(async {
            let keyring = Keyring::new().await?;
            keyring.unlock().await?;
            match value {
                Some(value) => keyring.create_item(&format!("Sotto: {key}"), &attributes(key), value, true).await,
                None => keyring.delete(&attributes(key)).await,
            }
        });
        done.ok()
    }
}

#[cfg(not(target_os = "linux"))]
mod system {
    use crate::app::APP_ID;
    use keyring::Entry;

    pub fn get(key: &str) -> Option<String> {
        Entry::new(APP_ID, key).ok()?.get_password().ok()
    }

    pub fn set(key: &str, value: Option<&str>) -> Option<()> {
        let entry = Entry::new(APP_ID, key).ok()?;
        match value {
            Some(value) => entry.set_password(value),
            None => entry.delete_credential(),
        }
        .ok()
    }
}

#[cfg(all(test, unix))]
mod tests {
    use super::*;
    use std::os::unix::fs::PermissionsExt;

    #[test]
    fn a_file_is_only_for_its_owner() {
        let file = std::env::temp_dir().join(format!("sotto-secret-{}", std::process::id()));
        fs::write(&file, "old and open to all").unwrap();
        write_private(&file, "new").unwrap();
        assert_eq!(fs::read_to_string(&file).unwrap(), "new");
        assert_eq!(fs::metadata(&file).unwrap().permissions().mode() & 0o777, 0o600);
        fs::remove_file(&file).unwrap();
    }
}
