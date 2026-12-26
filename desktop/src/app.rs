//! Starts the app: the library, the window and the keys.
use crate::assets::{Assets, load_fonts};
use crate::media_keys;
use crate::music::{Health, Music};
use crate::notice::Notice;
use crate::options::Options;
use crate::pages;
use crate::secrets::Keyring;
use crate::shell::{self, Shell};
use crate::sources;
use crate::theme::{Choice, Theme};
use crate::trouble;
use crate::ui::Overlays;
use crate::window_place;
use gpui::{AnyWindowHandle, App, AppContext, FutureExt, Render, Window, WindowBounds, WindowOptions};
use sotto::{Problem, Source};
use std::rc::Rc;
use std::time::{Duration, Instant};

/// Follows the freedesktop rules, so that desktops find the icon and the media keys of the app.
pub const APP_ID: &str = "org.sotto.Sotto";
/// How long another copy of the app has to answer.
const ANSWER: Duration = Duration::from_secs(2);

pub fn run(options: Options) {
    let start = Rc::new(Start { options, begun: Instant::now() });
    gpui_platform::application().with_assets(Assets).run(move |cx| {
        load_fonts(cx);
        Theme::init(start.options.theme.unwrap_or(Choice::System), cx);
        shell::bind_keys(cx);
        cx.on_window_closed(|cx, _| {
            // The notice closes its window when the one with the music is there.
            if cx.windows().is_empty() {
                sources::leave_now(cx);
                cx.quit();
            }
        })
        .detach();
        start.open(cx);
    });
}

/// How the app was started, to try it again when the library could not be opened.
pub struct Start {
    options: Options,
    begun: Instant,
}

impl Start {
    /// Opens the library and its window. When that is not possible, a window says why.
    fn open(self: &Rc<Self>, cx: &mut App) {
        let start = self.clone();
        match self.library(cx) {
            Ok(()) => self.window(None, cx),
            Err(Problem::IN_USE) => {
                // The other copy of the app knows the music and plays it, so the user wants that one.
                let executor = cx.background_executor().clone();
                cx.spawn(async move |cx| {
                    let raised = media_keys::raise_other().with_timeout(ANSWER, &executor).await.unwrap_or(false);
                    cx.update(|cx| if raised { cx.quit() } else { start.notice(Problem::IN_USE, cx) });
                })
                .detach();
            }
            Err(problem) => self.notice(problem, cx),
        }
    }

    /// From the button of the notice in `window`.
    pub fn again(self: &Rc<Self>, window: &mut Window, cx: &mut App) {
        match self.library(cx) {
            Ok(()) => {
                self.window(Some(window.window_handle()), cx);
            }
            Err(problem) => {
                let start = self.clone();
                window.replace_root(cx, |window, cx| Notice::new(problem, start, window, cx));
            }
        }
    }

    fn library(&self, cx: &mut App) -> Result<(), Problem> {
        let options = &self.options;
        let config = sotto::Config {
            data_folder: options.data.clone(),
            cache_folder: options.cache.clone(),
            silent: options.silent,
            // The app keeps the covers that it draws. Without a limit the library would hold each of them a second time.
            picture_memory: 8 << 20,
            secrets: options.keyring.then(|| Box::new(Keyring { folder: options.data.clone() }) as _),
            ..Default::default()
        };
        if let Err(problem) = Music::open(config, cx) {
            eprintln!("sotto: the library could not be opened: {problem}");
            return Err(problem);
        }
        if options.theme.is_none()
            && let Some(choice) = Choice::read(Music::library(cx).note(Choice::NOTE))
        {
            Theme::choose(choice, cx);
        }
        crate::search::Search::init(cx);
        Overlays::init(cx);
        Health::init(cx);
        trouble::init(cx);
        // The library never looks for changes by itself. Later the window does this whenever it comes to the front.
        let library = Music::library(cx);
        if library.source().source != Source::NONE {
            // What goes wrong comes as an event.
            let _ = library.scan(false);
        }
        Ok(())
    }

    /// Opens the window of the app. The one that it follows closes only then, because the app ends with its last window.
    fn window(&self, after: Option<AnyWindowHandle>, cx: &mut App) {
        let route = pages::find(self.options.page.as_deref(), cx);
        let then = move |window, cx: &mut App| {
            media_keys::connect(window, cx);
            if let Some(before) = after {
                let _ = before.update(cx, |_, window, _| window.remove_window());
            }
        };
        let place = window_place::last(self.options.size, cx);
        self.show(place, move |window, cx| Shell::new(route, window, cx), then, cx);
    }

    fn notice(self: &Rc<Self>, problem: Problem, cx: &mut App) {
        let start = self.clone();
        let place = window_place::first(self.options.size, cx);
        self.show(place, move |window, cx| Notice::new(problem, start, window, cx), |_, _| {}, cx);
    }

    /// Opens a window with this view.
    fn show<V: Render>(
        &self,
        place: WindowBounds,
        view: impl FnOnce(&mut Window, &mut gpui::Context<V>) -> V + 'static,
        then: impl FnOnce(AnyWindowHandle, &mut App) + 'static,
        cx: &mut App,
    ) {
        let options = WindowOptions {
            window_bounds: Some(place),
            window_min_size: Some(window_place::LEAST),
            app_id: Some(APP_ID.into()),
            titlebar: Some(gpui::TitlebarOptions { title: Some(crate::shared::texts::app_name().into()), ..Default::default() }),
            // Music goes on while another window is in front, and so do the progress line and the moving bars.
            inactive_frame_interval: None,
            ..Default::default()
        };
        let (measure, begun) = (self.options.measure, self.begun);
        let opened = cx.open_window(options, move |window, cx| {
            if measure {
                window.on_next_frame(move |_, _| eprintln!("first frame after {} ms", begun.elapsed().as_millis()));
            }
            cx.new(|cx| view(window, cx))
        });
        cx.spawn(async move |cx| match opened.await {
            Ok(window) => cx.update(|cx| then(window.into(), cx)),
            Err(problem) => {
                crate::report::fail(&format!("The window could not be opened: {problem:#}"));
                cx.update(|cx| cx.quit());
            }
        })
        .detach();
    }
}
