//! Everything about what plays: the panel with the queue and the lyrics, the page "Now playing", and the parts that they share with the
//! player bar.
pub mod buttons;
mod layout;
mod lyrics;
mod output;
mod page;
mod panel;
mod position;
mod queue;
mod volume;

pub use output::{open_outputs, output_icon};
pub use page::NowPlaying;
pub use panel::{Panel, floats};
pub use position::{Clock, Position, SKIP};
pub use volume::Volume;

use crate::music::Music;
use gpui::{App, AppContext, Context, Entity, Global, Task};
use sotto::{Event, Queue};
use std::cell::RefCell;
use std::rc::Rc;
use std::time::Duration;

/// Where a part of the player is drawn.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Place {
    /// In the player bar, or in the panel on the right.
    Frame,
    /// On the page "Now playing".
    Page,
}

/// What stands beside the page, or beside the large cover.
#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Side {
    Queue,
    Lyrics,
}

/// What of the player is open.
pub struct Stage {
    panel: Option<Side>,
    /// What the panel showed last, to open it there again.
    last: Side,
    page: bool,
    beside: Option<Side>,
    waits: bool,
    _waiting: Task<()>,
    /// Read when somebody asks for the first time after a change.
    up_next: RefCell<Option<Rc<UpNext>>>,
}

/// The tracks that are still to come.
pub struct UpNext {
    pub queue: Queue,
    /// The place of the first of them in the queue.
    pub first: usize,
    /// How long they are together, in ms.
    pub length: u64,
}

impl UpNext {
    pub fn count(&self) -> usize {
        self.queue.tracks().len() - self.first
    }
}

struct Handle(Entity<Stage>);
impl Global for Handle {}

/// A track that waits for the network shows it only after this time. Most of them begin sooner.
const PATIENCE: Duration = Duration::from_millis(400);

impl Stage {
    pub fn init(cx: &mut App) {
        let stage = cx.new(|cx| {
            cx.subscribe(&Music::entity(cx), |stage: &mut Stage, _, event, cx| match event {
                Event::Player => stage.watch(cx),
                Event::Queue | Event::Track(_) | Event::Library | Event::Source => {
                    stage.up_next.replace(None);
                    stage.watch(cx);
                    cx.notify();
                }
                _ => {}
            })
            .detach();
            Stage { panel: None, last: Side::Queue, page: false, beside: None, waits: false, _waiting: Task::ready(()), up_next: RefCell::default() }
        });
        cx.set_global(Handle(stage));
    }

    pub fn entity(cx: &App) -> Entity<Stage> {
        cx.global::<Handle>().0.clone()
    }

    fn get(cx: &App) -> &Stage {
        cx.global::<Handle>().0.read(cx)
    }

    /// What the panel shows, when it is open.
    pub fn panel(cx: &App) -> Option<Side> {
        Self::get(cx).panel
    }

    /// What the panel shows, or showed before it was closed.
    pub fn last(cx: &App) -> Side {
        Self::get(cx).last
    }

    /// Whether "Now playing" is open.
    pub fn page(cx: &App) -> bool {
        Self::get(cx).page
    }

    /// What "Now playing" shows beside the cover.
    pub fn beside(cx: &App) -> Option<Side> {
        Self::get(cx).beside
    }

    /// Whether the player has been waiting for the network for a while.
    pub fn waits(cx: &App) -> bool {
        Self::get(cx).waits
    }

    pub fn up_next(cx: &App) -> Rc<UpNext> {
        let stage = Self::get(cx);
        if let Some(known) = &*stage.up_next.borrow() {
            return known.clone();
        }
        let library = Music::library(cx);
        let queue = library.queue();
        let first = queue.current().map_or(queue.tracks().len(), |current| current + 1);
        let length = library.length_of(&queue.tracks()[first..]);
        let read = Rc::new(UpNext { queue, first, length });
        stage.up_next.replace(Some(read.clone()));
        read
    }

    /// Forgets the queue as it was, after a change by the user. The list shows it in the next frame and not after the event.
    pub fn read_again(cx: &mut App) {
        Self::change(cx, |stage| {
            stage.up_next.replace(None);
        });
    }

    fn change(cx: &mut App, how: impl FnOnce(&mut Stage)) {
        Self::entity(cx).update(cx, |stage, cx| {
            how(stage);
            cx.notify();
        });
    }

    /// The keys for the queue and the lyrics: they open and close them where the user looks.
    pub fn turn(side: Side, cx: &mut App) {
        Self::change(cx, |stage| {
            let shown = if stage.page { &mut stage.beside } else { &mut stage.panel };
            *shown = if *shown == Some(side) { None } else { Some(side) };
            if !stage.page {
                stage.last = side;
            }
        });
    }

    /// The button in the player bar.
    pub fn turn_panel(cx: &mut App) {
        Self::change(cx, |stage| stage.panel = if stage.panel.is_some() { None } else { Some(stage.last) });
    }

    pub fn show_in_panel(side: Side, cx: &mut App) {
        Self::change(cx, |stage| (stage.panel, stage.last) = (Some(side), side));
    }

    /// Opens "Now playing" with only the cover.
    pub fn open_page(cx: &mut App) {
        if Music::player(cx).track.is_some() {
            Self::change(cx, |stage| (stage.page, stage.beside) = (true, None));
        }
    }

    /// True when "Now playing" was open.
    pub fn close_page(cx: &mut App) -> bool {
        let open = Self::page(cx);
        if open {
            Self::change(cx, |stage| stage.page = false);
        }
        open
    }

    /// Notices that the player waits for the network, and that it goes on.
    fn watch(&mut self, cx: &mut Context<Self>) {
        let player = Music::player(cx);
        if player.track.is_none() {
            self.page = false;
        }
        if !(player.waiting && player.playing) {
            self._waiting = Task::ready(());
            if std::mem::take(&mut self.waits) {
                cx.notify();
            }
        } else if !self.waits && self._waiting.is_ready() {
            self._waiting = cx.spawn(async move |this, cx| {
                cx.background_executor().timer(PATIENCE).await;
                let _ = this.update(cx, |stage, cx| {
                    stage.waits = true;
                    cx.notify();
                });
            });
        }
    }
}
