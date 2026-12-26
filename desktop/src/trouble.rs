//! What goes wrong while music plays or is read, in one short message with what the user can do about it.
//!
//! Problems with an answer in place are not here: those of signing in stand in its dialog, those of folders in the settings.
use crate::music::{self, Music};
use crate::playing;
use crate::shared::texts;
use crate::sign_in::SignInDialog;
use crate::sources;
use crate::ui::{Message, Overlays, Press};
use gpui::{App, AppContext, Bounds, Context, Entity, Global, SharedString, Window, point, px, size};
use sotto::{Event, Item, Problem, Source};
use std::rc::Rc;

pub struct Trouble {
    /// The user knows that the server has gone. Until it is back, nothing more is said about it.
    lost: bool,
    /// The user was asked to sign in again. Until that worked, nothing more is said about it.
    asked: bool,
    /// The output that is in use, while it is there.
    output: Option<String>,
}

/// Keeps it alive as long as the app.
struct Handle(#[allow(dead_code)] Entity<Trouble>);
impl Global for Handle {}

/// Listens for problems from now on.
pub fn init(cx: &mut App) {
    let trouble = cx.new(|cx| {
        cx.subscribe(&Music::entity(cx), |trouble: &mut Trouble, _, event, cx| match *event {
            Event::Problem(problem, item) => trouble.problem(problem, item, cx),
            Event::Scan | Event::Source => trouble.source(cx),
            Event::Outputs => trouble.output(cx),
            Event::Downloads(item) => trouble.download(item, cx),
            _ => {}
        })
        .detach();
        Trouble { lost: false, asked: false, output: None }
    });
    trouble.update(cx, |trouble, cx| trouble.output(cx));
    cx.set_global(Handle(trouble));
}

/// The words for a problem that says enough by itself.
pub fn words(problem: Problem) -> &'static str {
    match problem {
        Problem::NO_MEMORY => texts::problem_no_memory(),
        Problem::NO_SPACE => texts::problem_disk_full(),
        Problem::NOT_FOUND => texts::problem_folder_missing(),
        Problem::NOT_ALLOWED => texts::problem_folder_not_allowed(),
        Problem::NO_CONNECTION => texts::problem_no_connection(),
        Problem::NOT_TRUSTED => texts::problem_not_trusted(),
        Problem::NO_OUTPUT => texts::problem_no_output_any(),
        Problem::NOT_SUPPORTED => texts::problem_not_supported(),
        _ => texts::problem_something_wrong(),
    }
}

impl Trouble {
    fn problem(&mut self, problem: Problem, item: Option<Item>, cx: &mut Context<Self>) {
        let source = Music::library(cx).source().source;
        let server = sources::name(source);
        match problem {
            Problem::NO_OUTPUT => no_output(cx),
            Problem::IN_USE => {
                let text = texts::problem_output_busy(&music::output_name(Music::library(cx).output()));
                tell(text, texts::problem_try_again(), |_, cx| Music::library(cx).set_playing(true), cx);
            }
            Problem::NO_CONNECTION if source != Source::LOCAL => {
                if !std::mem::replace(&mut self.lost, true) {
                    let again = move |_: &mut Window, cx: &mut App| {
                        let library = Music::library(cx);
                        let _ = library.scan(false);
                        match item {
                            Some(Item::Track(track)) if library.player().track != Some(track) => {
                                let _ = library.play(track, Some(0), false);
                            }
                            _ => library.set_playing(true),
                        }
                    };
                    tell(texts::problem_server_gone(server), texts::problem_try_again(), again, cx);
                }
            }
            Problem::SIGN_IN => self.sign_in(source, cx),
            _ => match item.and_then(|item| title(item, cx)) {
                Some(name) if matches!(problem, Problem::NOT_FOUND | Problem::NOT_ALLOWED) => {
                    Overlays::say(texts::problem_file_missing(&name), None, cx);
                }
                Some(name) if matches!(problem, Problem::BAD_FILE | Problem::NOT_SUPPORTED) => {
                    Overlays::say(texts::problem_bad_file(&name), None, cx);
                }
                _ => Overlays::say(words(problem), None, cx),
            },
        }
    }

    fn source(&mut self, cx: &mut Context<Self>) {
        let library = Music::library(cx);
        let source = library.source();
        let scan = library.scan_state();
        if source.connected {
            self.lost = false;
        }
        // The server took the password, so when it refuses the next time, that is news.
        if source.connected && !scan.running && scan.problem.is_none() {
            self.asked = false;
        }
        if source.source != Source::LOCAL && scan.problem == Some(Problem::SIGN_IN) {
            self.sign_in(source.source, cx);
        }
    }

    /// The password was changed, or the account is gone. What is here stays usable.
    fn sign_in(&mut self, source: Source, cx: &mut Context<Self>) {
        if source != Source::NONE && !std::mem::replace(&mut self.asked, true) {
            let ask = move |window: &mut Window, cx: &mut App| SignInDialog::open(source, window, cx);
            tell(texts::problem_sign_in_again(sources::name(source)), texts::sign_in_sign_in(), ask, cx);
        }
    }

    /// Notices when the output that is in use was unplugged.
    fn output(&mut self, cx: &mut Context<Self>) {
        let now = Music::library(cx).output().filter(|output| output.present()).map(|output| output.id().to_owned());
        let gone = self.output.is_some() && now.is_none();
        self.output = now;
        if gone {
            no_output(cx);
        }
    }

    fn download(&mut self, item: Option<Item>, cx: &mut Context<Self>) {
        let Some(item) = item else { return };
        if Music::library(cx).download_state(item).problem == Some(Problem::NO_SPACE) {
            Overlays::say(texts::download_no_space(), None, cx);
        }
    }
}

fn no_output(cx: &mut App) {
    let output = Music::library(cx).output();
    let text = match output {
        Some(output) => texts::problem_no_output(&music::output_name(Some(output))),
        None => texts::problem_no_output_any().to_owned(),
    };
    let choose = |window: &mut Window, cx: &mut App| {
        // Where the button for the outputs is, at the end of the player bar.
        let view = window.viewport_size();
        let at = Bounds::new(point(view.width - px(312. + 16.), view.height - px(80.)), size(px(120.), px(48.)));
        playing::open_outputs(at, window, cx);
    };
    tell(text, texts::problem_choose_another(), choose, cx);
}

fn tell(text: impl Into<SharedString>, word: &'static str, press: impl Fn(&mut Window, &mut App) + 'static, cx: &mut App) {
    let press: Press = Rc::new(press);
    Overlays::tell(Message::new(text).action(word, press), cx);
}

fn title(item: Item, cx: &App) -> Option<String> {
    match item {
        Item::Track(track) => Music::library(cx).row(track).map(|row| row.title().to_owned()),
        Item::Album(album) => Music::library(cx).row(album).map(|row| row.title().to_owned()),
        _ => None,
    }
}
