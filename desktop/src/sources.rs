//! The sources of music: their names, what is known about them, and what happens when the user chooses one.
use crate::music::Music;
use crate::shared::{icons, texts};
use crate::sign_in::SignInDialog;
use crate::trouble;
use crate::ui::{Icon, Overlays};
use gpui::{App, BorrowAppContext, Global, PathPromptOptions, SharedString, Window};
use sotto::{Problem, Source};
use std::path::{Path, PathBuf};
use std::rc::Rc;

/// In the order in which they are offered.
pub const ALL: [Source; 5] = [Source::LOCAL, Source::PLEX, Source::NAVIDROME, Source::JELLYFIN, Source::HIFI];

pub fn name(source: Source) -> &'static str {
    match source {
        Source::PLEX => texts::source_plex(),
        Source::HIFI => texts::source_hifi(),
        Source::NAVIDROME => texts::source_navidrome(),
        Source::JELLYFIN => texts::source_jellyfin(),
        _ => texts::source_local(),
    }
}

pub fn picture(source: Source) -> Icon {
    match source {
        Source::PLEX => icons::PLEX,
        Source::HIFI => icons::CLOUD,
        Source::NAVIDROME => icons::NAVIDROME,
        Source::JELLYFIN => icons::JELLYFIN,
        _ => icons::FOLDER,
    }
}

/// The line under the name: how many folders there are, or where the server is.
pub fn detail(source: Source, cx: &App) -> SharedString {
    let library = Music::library(cx);
    if source == Source::LOCAL {
        return match folders(cx).len() {
            0 => texts::output_this_computer().into(),
            count => texts::source_folders(count as u64).into(),
        };
    }
    library.known(source).map_or(texts::source_your_own_server().into(), |known| short(known.address).to_owned().into())
}

/// An address without what every address has.
pub fn short(address: &str) -> &str {
    let address = address.strip_prefix("https://").or_else(|| address.strip_prefix("http://")).unwrap_or(address);
    address.trim_end_matches('/')
}

/// Nothing was ever chosen, so the app starts with the question where the music is.
pub fn is_new(cx: &App) -> bool {
    let library = Music::library(cx);
    library.source().source == Source::NONE && library.folders().is_empty() && ALL[1..].iter().all(|&server| library.known(server).is_none())
}

/// Switches to a source. When nobody has signed in there yet, it asks for that first.
pub fn choose(source: Source, window: &mut Window, cx: &mut App) {
    let library = Music::library(cx);
    if library.source().source == source {
        return;
    }
    let done = if source == Source::LOCAL { library.use_files() } else { library.use_server(source) };
    match done {
        Ok(()) => {}
        Err(Problem::SIGN_IN) => SignInDialog::open(source, window, cx),
        Err(problem) => Overlays::warn(trouble::words(problem), cx),
    }
}

/// Lets the user choose folders in the window of the system, and reads the music in them.
pub fn pick_folders(cx: &mut App) {
    let picked = cx.prompt_for_paths(PathPromptOptions { files: false, directories: true, multiple: true, prompt: None });
    cx.spawn(async move |cx| match picked.await {
        Ok(Ok(Some(folders))) => cx.update(|cx| add_folders(&folders, cx)),
        Ok(Ok(None)) | Err(_) => {}
        // The desktop has nothing to choose folders with. They can still be dropped on the window.
        Ok(Err(_)) => cx.update(|cx| Overlays::warn(texts::problem_not_supported(), cx)),
    })
    .detach();
}

/// Reads the music in these folders from now on.
pub fn add_folders(paths: &[PathBuf], cx: &mut App) {
    let sotto = Music::sotto(cx);
    if Music::library(cx).source().source != Source::LOCAL && sotto.use_files().is_err() {
        return;
    }
    for path in paths {
        // One that was just removed is only hidden yet.
        let hidden = cx.default_global::<Leaving>().0.iter().position(|leaving| leaving == path);
        if let Some(at) = hidden {
            cx.global_mut::<Leaving>().0.remove(at);
            continue;
        }
        if let Err(problem) = sotto.add_folder(path) {
            Overlays::warn(trouble::words(problem), cx);
        }
    }
    cx.refresh_windows();
}

/// Folders that the user has removed. The library hears of it only when the message with "Undo" is gone, so that undoing reads nothing again.
#[derive(Default)]
struct Leaving(Vec<PathBuf>);
impl Global for Leaving {}

/// The folders that the user sees.
pub fn folders(cx: &App) -> Vec<PathBuf> {
    let leaving = cx.try_global::<Leaving>();
    let folders = Music::library(cx).folders().into_iter();
    folders.filter(|folder| leaving.is_none_or(|leaving| !leaving.0.iter().any(|path| path == folder))).map(Path::to_owned).collect()
}

/// The last part of a path, as a name for the folder.
pub fn folder_name(folder: &Path) -> String {
    folder.file_name().map_or_else(|| folder.display().to_string(), |name| name.to_string_lossy().into_owned())
}

pub fn remove_folder(folder: PathBuf, cx: &mut App) {
    cx.default_global::<Leaving>().0.push(folder.clone());
    let text = texts::message_folder_removed(&folder_name(&folder));
    let (back, gone) = (folder.clone(), folder);
    let undo = move |_: &mut Window, cx: &mut App| {
        let hidden = cx.global::<Leaving>().0.iter().any(|path| *path == back);
        if hidden {
            cx.update_global::<Leaving, _>(|leaving, _| leaving.0.retain(|path| *path != back));
        } else if let Err(problem) = Music::library(cx).add_folder(&back) {
            Overlays::warn(trouble::words(problem), cx);
        }
        cx.refresh_windows();
    };
    let leave = move |cx: &mut App| {
        if cx.global::<Leaving>().0.iter().any(|path| *path == gone) {
            let _ = Music::library(cx).remove_folder(&gone);
            cx.global_mut::<Leaving>().0.retain(|path| *path != gone);
        }
    };
    Overlays::tell(crate::ui::Message::new(text).undo(Rc::new(undo)).gone(leave), cx);
    cx.refresh_windows();
}

/// Tells the library about the folders whose message was still there when the app ends.
pub fn leave_now(cx: &mut App) {
    for folder in std::mem::take(&mut cx.default_global::<Leaving>().0) {
        let _ = Music::library(cx).remove_folder(folder);
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn addresses_are_shown_without_their_scheme() {
        assert_eq!(short("https://music.example.com/"), "music.example.com");
        assert_eq!(short("http://localhost:4533"), "localhost:4533");
        assert_eq!(short("nas/music"), "nas/music");
    }

    #[test]
    fn a_folder_is_called_by_its_last_part() {
        assert_eq!(folder_name(Path::new("/mnt/tank/Vinyl rips")), "Vinyl rips");
        assert_eq!(folder_name(Path::new("/")), "/");
    }
}
