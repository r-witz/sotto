//! Covers at the size they are drawn, kept while they are of use.
//!
//! A cover is asked for in device pixels. The library decodes and scales it on its own threads and sends
//! [`Event::Picture`](sotto::Event::Picture) when it is ready; then exactly the views that wait for it are drawn again.
use gpui::{App, Bounds, Corners, EntityId, ImageFrame, Point, RenderImage, Window, px, size};
use sotto::{CoverId, Picture, Sotto};
use std::cell::{Cell, RefCell};
use std::collections::HashMap;
use std::sync::Arc;
use std::task::Poll;
use std::time::{Duration, Instant};

/// How much memory the pictures may take that are not on screen, in bytes. About three screens full of covers.
const KEEP: usize = 24 << 20;

/// How many covers go to the graphics card in one frame before they are needed, and how many at most while a page scrolls.
const SEND: usize = 2;
const FRESH: usize = 3;

/// A view that is not older than this takes all covers that are ready: a page that opens should be complete soon.
const OPENING: Duration = Duration::from_secs(1);

/// Covers up to this size, those of the playlists in the sidebar, are asked for once. The library makes first what was asked for last, so
/// asking again would put them before the page.
const SMALL: u32 = 64;

pub struct Covers {
    sotto: Sotto,
    held: RefCell<HashMap<(CoverId, u32), Held>>,
    waiting: RefCell<HashMap<CoverId, Vec<(EntityId, u32)>>>,
    bytes: Cell<usize>,
    /// Counts the drawn frames, to know what was not used for the longest time.
    clock: Cell<u64>,
    /// When each view was drawn for the first time, and in which frame for the last time.
    views: RefCell<HashMap<EntityId, (Instant, u64)>>,
    /// Covers that were new in this frame.
    fresh: Cell<usize>,
    /// Pictures on their way to the graphics card.
    sending: RefCell<Vec<Arc<RenderImage>>>,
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
            waiting: RefCell::default(),
            bytes: Cell::new(0),
            clock: Cell::new(0),
            views: RefCell::default(),
            fresh: Cell::new(0),
            sending: RefCell::default(),
        }
    }

    /// The cover with sides of at most `side` device pixels. Until it is ready the same cover in another size, if there is one.
    /// The view that is being drawn is drawn again when it is.
    pub fn get(&self, cover: CoverId, side: u32, window: &Window) -> Option<Arc<RenderImage>> {
        let view = window.current_view();
        let mut held = self.held.borrow_mut();
        let now = self.clock.get();
        let opening = {
            let mut views = self.views.borrow_mut();
            let drawn = views.entry(view).or_insert_with(|| (Instant::now(), now));
            drawn.1 = now;
            drawn.0.elapsed() < OPENING
        };
        if let Some(found) = held.get_mut(&(cover, side)) {
            found.mark(view, now);
            return found.image.clone();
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
                self.keep(cover, side, view, picture.ok())
            }
            Poll::Pending => {
                let mut waiting = self.waiting.borrow_mut();
                let views = waiting.entry(cover).or_default();
                if !views.contains(&(view, side)) {
                    views.push((view, side));
                }
                let other = held.iter_mut().filter(|((id, _), held)| *id == cover && held.image.is_some()).max_by_key(|((_, side), _)| *side);
                other.and_then(|(_, other)| {
                    other.mark(view, now);
                    other.image.clone()
                })
            }
        }
    }

    /// Asks for a cover that may be needed later. The answer waits in the cache of the library.
    pub fn ask(&self, cover: CoverId, side: u32) {
        if !self.held.borrow().contains_key(&(cover, side)) {
            let _ = self.sotto.cover(cover, side);
        }
    }

    /// Brings a cover to the graphics card that will be needed in the next frames. `view` calls this whenever it is drawn.
    ///
    /// A new row of covers has some megabytes. Sent in the frame in which it appears, it would make that frame late.
    pub fn prepare(&self, cover: CoverId, side: u32, view: EntityId) {
        let mut held = self.held.borrow_mut();
        if let Some(found) = held.get_mut(&(cover, side)) {
            found.mark(view, self.clock.get());
            return;
        }
        drop(held);
        if self.fresh.get() < SEND {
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
        let Poll::Ready(picture) = self.sotto.cover(cover, side) else { return None };
        self.keep(cover, side, view, picture.ok())
    }

    fn keep(&self, cover: CoverId, side: u32, view: EntityId, picture: Option<Picture>) -> Option<Arc<RenderImage>> {
        self.fresh.set(self.fresh.get() + 1);
        let image = picture.and_then(|p| image(p.width(), p.height(), p.rgba()));
        let bytes = image.as_ref().map_or(0, |image| image.as_bytes(0).map_or(0, <[u8]>::len));
        self.bytes.set(self.bytes.get() + bytes);
        self.held.borrow_mut().insert((cover, side), Held { image: image.clone(), bytes, used: vec![(view, self.clock.get())] });
        image
    }

    /// A picture is ready: draws the views that wait for it. `None` stands for all of them.
    pub fn arrived(&self, cover: Option<CoverId>, cx: &mut App) {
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
        let gone: Vec<Held> = self.held.borrow_mut().extract_if(|(id, _), _| cover.is_none_or(|cover| cover == *id)).map(|(_, held)| held).collect();
        self.drop_all(gone, cx);
        cx.refresh_windows();
    }

    /// Starts a new frame, and once in a while gives memory back.
    pub fn next_frame(&self, cx: &mut App) {
        let now = self.clock.get() + 1;
        self.clock.set(now);
        self.fresh.set(0);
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

    /// A view is gone: nothing of it is on screen any more.
    pub fn forget(&self, view: EntityId) {
        self.views.borrow_mut().remove(&view);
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

/// A picture for GPUI, from RGBA pixels.
pub fn image(width: u32, height: u32, rgba: &[u8]) -> Option<Arc<RenderImage>> {
    let mut pixels = rgba.to_vec();
    for pixel in pixels.as_chunks_mut::<4>().0 {
        pixel.swap(0, 2);
    }
    let frame = ImageFrame::from_bgra(width, height, pixels, Duration::ZERO).ok()?;
    Some(Arc::new(RenderImage::from_frames([frame])))
}
