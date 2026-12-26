//! Covers at the size they are drawn, kept while they are of use.
//!
//! A cover is asked for in device pixels. The library decodes and scales it on its own threads and sends
//! [`Event::Picture`](sotto::Event::Picture) when it is ready; then exactly the views that wait for it are drawn again.
use super::Music;
use super::baked::{self, Bake};
use crate::window_place;
use gpui::{App, Bounds, Corners, EntityId, ImageFrame, Point, RenderImage, Task, Window, px, size};
use sotto::{CoverId, Picture, Problem, Sotto};
use std::cell::{Cell, RefCell};
use std::collections::{HashMap, HashSet};
use std::sync::Arc;
use std::task::Poll;
use std::time::{Duration, Instant};

/// How much memory all pictures may take, in bytes, unless even more is on screen. The graphics card holds them a second time, and the library
/// has them on disk.
const KEEP: usize = 20 << 20;

/// How many covers go to the graphics card in one frame before they are needed, and how many at most while a page scrolls.
const SEND: usize = 2;
const FRESH: usize = 3;

/// A view that is not older than this takes all covers that are ready: a page that opens should be complete soon.
const OPENING: Duration = Duration::from_secs(1);

/// Covers up to this size, those of the playlists in the sidebar, are asked for once. The library makes first what was asked for last, so
/// asking again would put them before the page.
const SMALL: u32 = 64;

/// Covers that a server did not give are asked for again after this time, and after twice as long each time it was in vain. The library itself
/// does not try again for ten seconds.
const AGAIN: Duration = Duration::from_secs(11);
const AGAIN_MOST: Duration = Duration::from_secs(300);

/// A picture that is held, with its size in device pixels.
#[derive(Clone, Copy, PartialEq, Eq, Hash, PartialOrd, Ord)]
enum Key {
    Cover(CoverId, u32),
    /// See [`baked`](super::baked). Width and height.
    Baked(Bake, [Option<CoverId>; 4], u32, u32),
}

impl Key {
    fn shows(&self, cover: CoverId) -> bool {
        match self {
            Key::Cover(id, _) => *id == cover,
            Key::Baked(_, parts, _, _) => parts.contains(&Some(cover)),
        }
    }
}

pub struct Covers {
    sotto: Sotto,
    held: RefCell<HashMap<Key, Held>>,
    /// Tiles that are being made, and the views that wait for them.
    baking: RefCell<HashMap<Key, Vec<EntityId>>>,
    waiting: RefCell<HashMap<CoverId, Vec<(EntityId, u32)>>>,
    bytes: Cell<usize>,
    /// Counts the drawn frames, to know what was not used for the longest time.
    clock: Cell<u64>,
    /// When each view was drawn for the first time, and in which frame for the last time.
    views: RefCell<HashMap<EntityId, (Instant, u64)>>,
    /// The frame in which everything on screen is drawn, because the page has changed. A view that is not drawn in it is gone.
    all_drawn: Cell<Option<u64>>,
    /// What could not be had, but maybe later, and the wait until then.
    failed: RefCell<Vec<Key>>,
    again: RefCell<Option<Task<()>>>,
    wait: Cell<Duration>,
    /// Covers that were new in this frame.
    fresh: Cell<usize>,
    /// Until then the page flies past, so nothing new is asked for.
    rests: Cell<Option<Instant>>,
    /// Pictures on their way to the graphics card.
    sending: RefCell<Vec<Arc<RenderImage>>>,
    /// While the page changes its width in every frame, covers keep the size that they have.
    pub holding: Cell<bool>,
}

struct Held {
    /// `None` when the picture cannot be read.
    image: Option<Arc<RenderImage>>,
    bytes: usize,
    /// The views that drew it, and in which frame.
    used: Vec<(EntityId, u64)>,
}

impl Held {
    fn mark(&mut self, view: EntityId, frame: u64) {
        match self.used.iter_mut().find(|(id, _)| *id == view) {
            Some(used) => used.1 = frame,
            None => self.used.push((view, frame)),
        }
    }
    fn last_used(&self) -> u64 {
        self.used.iter().map(|(_, frame)| *frame).max().unwrap_or(0)
    }
}

impl Covers {
    pub fn new(sotto: Sotto) -> Self {
        Self {
            sotto,
            held: RefCell::default(),
            baking: RefCell::default(),
            waiting: RefCell::default(),
            bytes: Cell::new(0),
            clock: Cell::new(0),
            views: RefCell::default(),
            all_drawn: Cell::new(None),
            failed: RefCell::default(),
            again: RefCell::default(),
            wait: Cell::new(AGAIN),
            fresh: Cell::new(0),
            rests: Cell::new(None),
            sending: RefCell::default(),
            holding: Cell::new(false),
        }
    }

    /// The cover with sides of at most `side` device pixels. Until it is ready the same cover in another size, if there is one.
    /// The view that is being drawn is drawn again when it is.
    pub fn get(&self, cover: CoverId, side: u32, window: &Window) -> Option<Arc<RenderImage>> {
        let (view, now) = (window.current_view(), self.clock.get());
        let opening = self.drawing(view) < OPENING;
        let mut held = self.held.borrow_mut();
        if let Some(found) = held.get_mut(&Key::Cover(cover, side)) {
            found.mark(view, now);
            return found.image.clone();
        }
        if self.rests() {
            return Self::other_size(&mut held, cover, view, now);
        }
        if self.holding.get()
            && let Some(other) = Self::other_size(&mut held, cover, view, now)
        {
            return Some(other);
        }
        let asked = side <= SMALL && self.waiting.borrow().get(&cover).is_some_and(|views| views.contains(&(view, side)));
        match if asked { Poll::Pending } else { self.sotto.cover(cover, side) } {
            // A page opens with all its covers. Later, when it scrolls, only a few new ones fit into a frame, and the next frame goes on.
            Poll::Ready(_) if !opening && self.fresh.get() >= FRESH => {
                window.request_animation_frame();
                None
            }
            Poll::Ready(picture) => {
                drop(held);
                if picture.as_ref().is_err_and(passes) {
                    self.failed(Key::Cover(cover, side), window);
                }
                self.keep_cover(cover, side, view, picture.ok())
            }
            Poll::Pending => {
                self.wait(cover, side, view);
                Self::other_size(&mut held, cover, view, now)
            }
        }
    }

    /// A picture for a tile, from one cover or the four of a playlist, in device pixels. The view that is being drawn is drawn again when it is
    /// ready.
    pub fn baked(
        &self,
        how: Bake,
        parts: [Option<CoverId>; 4],
        (width, height): (u32, u32),
        window: &Window,
        cx: &mut App,
    ) -> Option<Arc<RenderImage>> {
        let (view, key) = (window.current_view(), Key::Baked(how, parts, width, height));
        self.drawing(view);
        if let Some(found) = self.held.borrow_mut().get_mut(&key) {
            found.mark(view, self.clock.get());
            return found.image.clone();
        }
        if let Some(views) = self.baking.borrow_mut().get_mut(&key) {
            if !views.contains(&view) {
                views.push(view);
            }
            return None;
        }
        let one = parts[1].is_none();
        let side = if one { width.max(height) } else { width.max(height).div_ceil(2) };
        let (mut pictures, mut later) = (Vec::with_capacity(4), false);
        for cover in parts.into_iter().take(if one { 1 } else { 4 }) {
            match cover.map(|cover| (cover, self.sotto.cover(cover, side))) {
                Some((_, Poll::Ready(picture))) => {
                    later |= picture.as_ref().is_err_and(passes);
                    pictures.push(picture.ok());
                }
                Some((cover, Poll::Pending)) => self.wait(cover, side, view),
                None => pictures.push(None),
            }
        }
        if pictures.len() < if one { 1 } else { 4 } {
            return None;
        }
        self.baking.borrow_mut().insert(key, vec![view]);
        if later {
            self.failed(key, window);
        }
        let scale = window_place::scale(window);
        let image = cx.background_executor().spawn(async move { baked::bake(how, &pictures, width as usize, height as usize, scale) });
        cx.spawn(async move |cx| {
            let image = image.await;
            cx.update(|cx| {
                let covers = Music::covers(cx);
                // Not in the list any more: one of its covers has changed meanwhile.
                let Some(views) = covers.baking.borrow_mut().remove(&key) else { return };
                covers.keep(key, view, image);
                views.into_iter().for_each(|view| cx.notify(view));
            })
        })
        .detach();
        None
    }

    /// Remembers that `view` is being drawn, and tells since when it exists.
    fn drawing(&self, view: EntityId) -> Duration {
        let now = self.clock.get();
        let mut views = self.views.borrow_mut();
        let drawn = views.entry(view).or_insert_with(|| (Instant::now(), now));
        drawn.1 = now;
        drawn.0.elapsed()
    }

    fn wait(&self, cover: CoverId, side: u32, view: EntityId) {
        let mut waiting = self.waiting.borrow_mut();
        let views = waiting.entry(cover).or_default();
        if !views.contains(&(view, side)) {
            views.push((view, side));
        }
    }

    /// The largest picture of a cover that is there already.
    fn other_size(held: &mut HashMap<Key, Held>, cover: CoverId, view: EntityId, now: u64) -> Option<Arc<RenderImage>> {
        let sizes = held.iter_mut().filter_map(|(key, held)| match key {
            Key::Cover(id, side) if *id == cover && held.image.is_some() => Some((*side, held)),
            _ => None,
        });
        let (_, other) = sizes.max_by_key(|(side, _)| *side)?;
        other.mark(view, now);
        other.image.clone()
    }

    /// For so long, nothing is asked for that is not here, because the user drags a page past. Whoever calls this draws the page again afterwards.
    pub fn rest(&self, time: Duration) {
        self.rests.set(Some(Instant::now() + time));
    }

    fn rests(&self) -> bool {
        self.rests.get().is_some_and(|until| Instant::now() < until)
    }

    /// Asks for a cover that may be needed later. The answer waits in the cache of the library.
    pub fn ask(&self, cover: CoverId, side: u32) {
        if !self.rests() && !self.held.borrow().contains_key(&Key::Cover(cover, side)) {
            let _ = self.sotto.cover(cover, side);
        }
    }

    /// Brings a cover to the graphics card that will be needed in the next frames. `view` calls this whenever it is drawn.
    ///
    /// A new row of covers has some megabytes. Sent in the frame in which it appears, it would make that frame late.
    pub fn prepare(&self, cover: CoverId, side: u32, view: EntityId) {
        let mut held = self.held.borrow_mut();
        if let Some(found) = held.get_mut(&Key::Cover(cover, side)) {
            found.mark(view, self.clock.get());
            return;
        }
        drop(held);
        if self.fresh.get() < SEND && !self.rests() {
            self.sending.borrow_mut().extend(self.get_ready(cover, side, view));
        }
    }

    /// Draws the covers that `prepare` found, one pixel large. It belongs behind everything else: GPUI sends a picture when it is drawn first.
    pub fn send(&self, window: &mut Window) {
        for image in self.sending.borrow_mut().drain(..) {
            let pixel = Bounds::new(Point::default(), size(px(1.), px(1.)));
            // A picture that cannot be sent now is sent when it is on screen.
            let _ = window.paint_image(pixel, pixel, Corners::default(), image, 0, false);
        }
    }

    fn get_ready(&self, cover: CoverId, side: u32, view: EntityId) -> Option<Arc<RenderImage>> {
        // What fails here is asked for again when it is on screen.
        let Poll::Ready(Ok(picture)) = self.sotto.cover(cover, side) else { return None };
        self.keep_cover(cover, side, view, Some(picture))
    }

    fn keep_cover(&self, cover: CoverId, side: u32, view: EntityId, picture: Option<Picture>) -> Option<Arc<RenderImage>> {
        self.fresh.set(self.fresh.get() + 1);
        self.keep(Key::Cover(cover, side), view, picture.and_then(|p| image(p.width(), p.height(), p.rgba())))
    }

    fn failed(&self, key: Key, window: &Window) {
        self.failed.borrow_mut().push(key);
        window.on_next_frame(|_, cx| Music::covers(cx).wait_for_failed(cx));
    }

    fn wait_for_failed(&self, cx: &mut App) {
        let mut again = self.again.borrow_mut();
        if again.is_some() {
            return;
        }
        let wait = self.wait.get();
        self.wait.set((wait * 2).min(AGAIN_MOST));
        *again = Some(cx.spawn(async move |cx| {
            cx.background_executor().timer(wait).await;
            cx.update(|cx| Music::covers(cx).try_again(cx));
        }));
    }

    /// Asks for everything again that a server did not give.
    fn try_again(&self, cx: &mut App) {
        // This may run in the task itself, which has nothing left to do then.
        if let Some(task) = self.again.take() {
            task.detach();
        }
        let failed = self.failed.take();
        let gone: Vec<Held> = failed.iter().filter_map(|key| self.held.borrow_mut().remove(key)).collect();
        let views: HashSet<EntityId> = gone.iter().flat_map(|held| held.used.iter().map(|(view, _)| *view)).collect();
        self.drop_all(gone, cx);
        views.into_iter().for_each(|view| cx.notify(view));
    }

    /// Something has changed with the source, and its server answers. A wait that has become long ends then.
    pub fn server_answers(&self, cx: &mut App) {
        if !self.failed.borrow().is_empty() && self.wait.get() > AGAIN * 2 {
            self.wait.set(AGAIN);
            self.try_again(cx);
        }
    }

    fn keep(&self, key: Key, view: EntityId, image: Option<Arc<RenderImage>>) -> Option<Arc<RenderImage>> {
        let bytes = image.as_ref().map_or(0, |image| image.as_bytes(0).map_or(0, <[u8]>::len));
        self.bytes.set(self.bytes.get() + bytes);
        self.held.borrow_mut().insert(key, Held { image: image.clone(), bytes, used: vec![(view, self.clock.get())] });
        image
    }

    /// A picture is ready: draws the views that wait for it. `None` stands for all of them.
    pub fn arrived(&self, cover: Option<CoverId>, cx: &mut App) {
        if self.failed.borrow().is_empty() {
            self.wait.set(AGAIN);
        }
        let mut waiting = self.waiting.borrow_mut();
        let views: Vec<_> = match cover {
            Some(cover) => waiting.remove(&cover).unwrap_or_default(),
            None => waiting.drain().flat_map(|(_, views)| views).collect(),
        };
        drop(waiting);
        for (view, _) in views {
            cx.notify(view);
        }
    }

    /// The library has a different picture for a cover: forgets the old one.
    pub fn changed(&self, cover: Option<CoverId>, cx: &mut App) {
        let old = |key: &Key| cover.is_none_or(|cover| key.shows(cover));
        self.baking.borrow_mut().retain(|key, _| !old(key));
        let gone: Vec<Held> = self.held.borrow_mut().extract_if(|key, _| old(key)).map(|(_, held)| held).collect();
        self.drop_all(gone, cx);
        cx.refresh_windows();
    }

    /// Starts a new frame, and once in a while gives memory back.
    pub fn next_frame(&self, cx: &mut App) {
        let now = self.clock.get() + 1;
        self.clock.set(now);
        self.fresh.set(0);
        if self.all_drawn.get().is_some_and(|all| all < now) {
            self.forget_gone();
        }
        if self.bytes.get() <= KEEP {
            return;
        }
        let mut held = self.held.borrow_mut();
        let views = self.views.borrow();
        // A view that is not drawn again still shows the pictures of its last frame. They stay, even above the limit.
        let shown = |held: &Held| held.used.iter().any(|(view, frame)| views.get(view).is_some_and(|(_, last)| last == frame));
        let mut old: Vec<_> = held.iter().filter(|(_, held)| !shown(held)).map(|(key, held)| (held.last_used(), *key)).collect();
        old.sort_unstable();
        let mut bytes = self.bytes.get();
        let mut gone = Vec::new();
        for (_, key) in old {
            // Goes well below the limit, so that this does not happen again in the next frame.
            if bytes <= KEEP * 3 / 4 {
                break;
            }
            if let Some(held) = held.remove(&key) {
                bytes -= held.bytes;
                gone.push(held);
            }
        }
        drop((held, views));
        if !gone.is_empty() {
            self.drop_all(gone, cx);
        }
    }

    /// The page changes, so the next frame draws everything that is on screen from now on.
    pub fn new_page(&self, window: &mut Window) {
        window.refresh();
        self.all_drawn.set(Some(self.clock.get() + 1));
    }

    /// Forgets the views that were not drawn when everything was: pages, and the lists, dialogs and menus in them. Their pictures would stay for
    /// ever, because a view that is not drawn again keeps what it shows.
    fn forget_gone(&self) {
        let Some(all) = self.all_drawn.take() else { return };
        let mut views = self.views.borrow_mut();
        views.retain(|_, (_, last)| *last >= all);
        for held in self.held.borrow_mut().values_mut() {
            let last = held.last_used();
            held.used.retain(|(view, frame)| *frame == last || views.contains_key(view));
        }
    }

    /// Removes pictures from the graphics card too, which nobody else does.
    fn drop_all(&self, gone: Vec<Held>, cx: &mut App) {
        self.bytes.set(self.bytes.get() - gone.iter().map(|held| held.bytes).sum::<usize>());
        let images: Vec<_> = gone.into_iter().filter_map(|held| held.image).collect();
        cx.defer(move |cx| {
            for image in images {
                cx.drop_image(image, None);
            }
        });
    }
}

/// Whether another try may help. A broken picture stays broken, and what the server does not have it will not have in a minute.
fn passes(problem: &Problem) -> bool {
    !matches!(*problem, Problem::BAD_FILE | Problem::NOT_FOUND)
}

/// A picture for GPUI, from RGBA pixels.
pub fn image(width: u32, height: u32, rgba: &[u8]) -> Option<Arc<RenderImage>> {
    let mut pixels = rgba.to_vec();
    for pixel in pixels.as_chunks_mut::<4>().0 {
        pixel.swap(0, 2);
    }
    from_bgra(width, height, pixels)
}

pub fn from_bgra(width: u32, height: u32, pixels: Vec<u8>) -> Option<Arc<RenderImage>> {
    let frame = ImageFrame::from_bgra(width, height, pixels, Duration::ZERO).ok()?;
    Some(Arc::new(RenderImage::from_frames([frame])))
}
