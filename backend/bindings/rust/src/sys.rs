//! `sotto.h` as it is, made by tools/gen_sys.py. What everything means is written there; everything here is unsafe to call.
#![allow(non_camel_case_types, missing_docs)]
use core::ffi::{c_char, c_void};

pub const SOTTO_LAYOUT: u32 = 2819422134;
#[repr(C)]
pub struct sotto {
    _private: [u8; 0],
    _pinned: core::marker::PhantomData<(*mut u8, core::marker::PhantomPinned)>,
}
pub type sotto_id = u32;
pub const SOTTO_OK: i32 = 0;
pub const SOTTO_BAD_ARGUMENT: i32 = -1;
pub const SOTTO_NO_MEMORY: i32 = -2;
pub const SOTTO_NO_SPACE: i32 = -3;
pub const SOTTO_NOT_FOUND: i32 = -4;
pub const SOTTO_NOT_ALLOWED: i32 = -5;
pub const SOTTO_BAD_FILE: i32 = -6;
pub const SOTTO_NO_CONNECTION: i32 = -7;
pub const SOTTO_SIGN_IN: i32 = -8;
pub const SOTTO_SERVER: i32 = -9;
pub const SOTTO_NO_OUTPUT: i32 = -10;
pub const SOTTO_IN_USE: i32 = -11;
pub const SOTTO_NOT_SUPPORTED: i32 = -12;
pub const SOTTO_NOT_TRUSTED: i32 = -13;
pub const SOTTO_NOTHING: u32 = 0;
pub const SOTTO_TRACK: u32 = 1;
pub const SOTTO_ALBUM: u32 = 2;
pub const SOTTO_ARTIST: u32 = 3;
pub const SOTTO_PLAYLIST: u32 = 4;
pub const SOTTO_GENRE: u32 = 5;
pub const SOTTO_DECADE: u32 = 6;
pub const SOTTO_EVERYTHING: u32 = 7;
pub const SOTTO_MIXED: u32 = 8;
pub const SOTTO_LIKED: u32 = 1;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_request {
    pub id: u64,
    pub method: *const c_char,
    pub url: *const c_char,
    pub headers: *const *const c_char,
    pub body: *const c_void,
    pub body_size: usize,
    pub background: i32,
}
pub type sotto_file_add = unsafe extern "C" fn(to: *mut c_void, path: *const c_char, is_folder: i32, size: u64, modified: i64);
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_files {
    pub list: Option<unsafe extern "C" fn(user: *mut c_void, folder: *const c_char, add: sotto_file_add, to: *mut c_void) -> i32>,
    pub open: Option<unsafe extern "C" fn(user: *mut c_void, path: *const c_char, size: *mut u64) -> *mut c_void>,
    pub read: Option<unsafe extern "C" fn(user: *mut c_void, file: *mut c_void, offset: u64, buffer: *mut c_void, size: usize) -> i64>,
    pub close: Option<unsafe extern "C" fn(user: *mut c_void, file: *mut c_void)>,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_host {
    pub user: *mut c_void,
    pub wake: Option<unsafe extern "C" fn(user: *mut c_void)>,
    pub http: Option<unsafe extern "C" fn(user: *mut c_void, request: *const sotto_request)>,
    pub http_cancel: Option<unsafe extern "C" fn(user: *mut c_void, id: u64)>,
    pub http_now: Option<unsafe extern "C" fn(user: *mut c_void, request: *const sotto_request, buffer: *mut c_void, size: usize) -> i64>,
    pub files: *const sotto_files,
    pub secret_get: Option<unsafe extern "C" fn(user: *mut c_void, key: *const c_char, value: *mut c_char, size: usize) -> i32>,
    pub secret_set: Option<unsafe extern "C" fn(user: *mut c_void, key: *const c_char, value: *const c_char)>,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_config {
    pub layout: u32,
    pub data_folder: *const c_char,
    pub cache_folder: *const c_char,
    pub device_name: *const c_char,
    pub host: *const sotto_host,
    pub manual: i32,
    pub threads: i32,
    pub silent: i32,
    pub cache_bytes: u64,
    pub picture_memory: u64,
}
pub const SOTTO_EVENT_NONE: i32 = 0;
pub const SOTTO_EVENT_SOURCE: i32 = 1;
pub const SOTTO_EVENT_SIGN_IN: i32 = 2;
pub const SOTTO_EVENT_LIBRARY: i32 = 3;
pub const SOTTO_EVENT_SCAN: i32 = 4;
pub const SOTTO_EVENT_TRACK: i32 = 5;
pub const SOTTO_EVENT_PLAYER: i32 = 6;
pub const SOTTO_EVENT_QUEUE: i32 = 7;
pub const SOTTO_EVENT_OUTPUTS: i32 = 8;
pub const SOTTO_EVENT_LIKES: i32 = 9;
pub const SOTTO_EVENT_PLAYLISTS: i32 = 10;
pub const SOTTO_EVENT_HOME: i32 = 11;
pub const SOTTO_EVENT_PICTURE: i32 = 12;
pub const SOTTO_EVENT_LYRICS: i32 = 13;
pub const SOTTO_EVENT_DOWNLOADS: i32 = 14;
pub const SOTTO_EVENT_PROBLEM: i32 = 15;
pub const SOTTO_EVENT_COVERS: i32 = 16;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_event {
    pub r#type: i32,
    pub problem: i32,
    pub kind: u32,
    pub id: sotto_id,
}
pub const SOTTO_SOURCE_NONE: u32 = 0;
pub const SOTTO_SOURCE_LOCAL: u32 = 1;
pub const SOTTO_SOURCE_NAVIDROME: u32 = 2;
pub const SOTTO_SOURCE_JELLYFIN: u32 = 3;
pub const SOTTO_SOURCE_PLEX: u32 = 4;
pub const SOTTO_SOURCE_HIFI: u32 = 5;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_source {
    pub r#type: u32,
    pub name: *const c_char,
    pub address: *const c_char,
    pub user: *const c_char,
    pub can_download: i32,
    pub can_choose_quality: i32,
    pub saves_albums: i32,
    pub connected: i32,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_scan_state {
    pub running: i32,
    pub done: u32,
    pub total: u32,
    pub added: u32,
    pub changed: u32,
    pub removed: u32,
    pub unreadable: u32,
    pub problem: i32,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_sign_in_state {
    pub r#type: u32,
    pub running: i32,
    pub problem: i32,
    pub code: *const c_char,
    pub link: *const c_char,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_list {
    pub kind: u32,
    pub count: u32,
    pub ids: *const sotto_id,
    pub kinds: *const u8,
}
pub const SOTTO_SORT_OWN: u32 = 0;
pub const SOTTO_SORT_ADDED: u32 = 1;
pub const SOTTO_SORT_NAME: u32 = 2;
pub const SOTTO_SORT_ARTIST: u32 = 3;
pub const SOTTO_SORT_YEAR: u32 = 4;
pub const SOTTO_SORT_COUNT: u32 = 5;
pub const SOTTO_FILTER_NONE: u32 = 0;
pub const SOTTO_FILTER_HERE: u32 = 1;
pub const SOTTO_FILTER_HIRES: u32 = 2;
pub const SOTTO_FILTER_ALONE: u32 = 3;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_mark {
    pub index: u32,
    pub value: u32,
}
pub const SOTTO_CODEC_UNKNOWN: u32 = 0;
pub const SOTTO_CODEC_PCM: u32 = 1;
pub const SOTTO_CODEC_FLAC: u32 = 2;
pub const SOTTO_CODEC_ALAC: u32 = 3;
pub const SOTTO_CODEC_WAVPACK: u32 = 4;
pub const SOTTO_CODEC_APE: u32 = 5;
pub const SOTTO_CODEC_DSD: u32 = 6;
pub const SOTTO_CODEC_MP3: u32 = 7;
pub const SOTTO_CODEC_AAC: u32 = 8;
pub const SOTTO_CODEC_VORBIS: u32 = 9;
pub const SOTTO_CODEC_OPUS: u32 = 10;
pub const SOTTO_CODEC_WMA: u32 = 11;
pub const SOTTO_CODEC_OTHER: u32 = 12;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_format {
    pub codec: u32,
    pub rate: u32,
    pub bits: u32,
    pub channels: u32,
    pub kbps: u32,
    pub lossless: i32,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_track {
    pub id: sotto_id,
    pub album: sotto_id,
    pub artist: sotto_id,
    pub cover: sotto_id,
    pub title: *const c_char,
    pub artist_name: *const c_char,
    pub album_title: *const c_char,
    pub length: u32,
    pub disc: u32,
    pub number: u32,
    pub year: u32,
    pub plays: u32,
    pub liked: i32,
    pub here: i32,
    pub gone: i32,
    pub format: sotto_format,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_album {
    pub id: sotto_id,
    pub artist: sotto_id,
    pub cover: sotto_id,
    pub title: *const c_char,
    pub artist_name: *const c_char,
    pub genre: *const c_char,
    pub label: *const c_char,
    pub year: u32,
    pub tracks: u32,
    pub discs: u32,
    pub several_artists: i32,
    pub length: u64,
    pub added: i64,
    pub liked: i32,
    pub here: i32,
    pub format: sotto_format,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_artist {
    pub id: sotto_id,
    pub cover: sotto_id,
    pub name: *const c_char,
    pub genres: *const c_char,
    pub albums: u32,
    pub tracks: u32,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_playlist {
    pub id: sotto_id,
    pub title: *const c_char,
    pub tracks: u32,
    pub length: u64,
    pub covers: u32,
    pub cover: [sotto_id; 6],
    pub can_edit: i32,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_tile {
    pub kind: u32,
    pub id: sotto_id,
    pub name: *const c_char,
    pub albums: u32,
    pub cover: sotto_id,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_row {
    pub kind: u32,
    pub id: sotto_id,
    pub cover: sotto_id,
    pub count: u32,
    pub several_artists: i32,
    pub title: *const c_char,
    pub subtitle: *const c_char,
    pub played: i64,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_results {
    pub best_kind: u32,
    pub best: sotto_id,
    pub tracks: sotto_list,
    pub albums: sotto_list,
    pub artists: sotto_list,
    pub playlists: sotto_list,
    pub matches: *const u32,
    pub lyrics: sotto_list,
    pub lines: *const u32,
    pub texts: *const *const c_char,
    pub times: *const u32,
}
pub const SOTTO_MOST_PINS: u32 = 9;
pub const SOTTO_HOME_ADDED: u32 = 0;
pub const SOTTO_HOME_PLAYLISTS: u32 = 1;
pub const SOTTO_HOME_UNPLAYED: u32 = 2;
pub const SOTTO_HOME_FORGOTTEN: u32 = 3;
pub const SOTTO_HOME_ARTISTS: u32 = 4;
pub const SOTTO_HOME_SECTIONS: u32 = 5;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_download_state {
    pub tracks: u32,
    pub done: u32,
    pub bytes: u64,
    pub bytes_done: u64,
    pub running: i32,
    pub problem: i32,
    pub waiting: i32,
}
pub const SOTTO_ANY: u32 = 4294967295;
pub const SOTTO_REPEAT_OFF: u32 = 0;
pub const SOTTO_REPEAT_ALL: u32 = 1;
pub const SOTTO_REPEAT_ONE: u32 = 2;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_player {
    pub playing: i32,
    pub waiting: i32,
    pub track: sotto_id,
    pub entry: u32,
    pub length: u32,
    pub position: f64,
    pub at: f64,
    pub volume: f32,
    pub muted: i32,
    pub repeat: u32,
    pub shuffle: i32,
    pub can_next: i32,
    pub can_previous: i32,
    pub from_kind: u32,
    pub from: sotto_id,
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_queue {
    pub count: u32,
    pub current: u32,
    pub tracks: *const sotto_id,
    pub entries: *const u32,
}
pub const SOTTO_OUTPUT_OTHER: u32 = 0;
pub const SOTTO_OUTPUT_BUILT_IN: u32 = 1;
pub const SOTTO_OUTPUT_USB: u32 = 2;
pub const SOTTO_OUTPUT_BLUETOOTH: u32 = 3;
pub const SOTTO_OUTPUT_SCREEN: u32 = 4;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_output {
    pub id: *const c_char,
    pub name: *const c_char,
    pub in_use: i32,
    pub present: i32,
    pub is_default: i32,
    pub can_direct: i32,
    pub rate: u32,
    pub bits: u32,
    pub r#type: u32,
}
pub const SOTTO_EQ_BANDS: u32 = 10;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_sound {
    pub same_volume: i32,
    pub crossfade: u32,
    pub quality: u32,
    pub quality_mobile: u32,
    pub direct: i32,
}
pub const SOTTO_DSD_CONVERT: u32 = 0;
pub const SOTTO_DSD_DOP: u32 = 1;
pub const SOTTO_PATH_LOSSY: u32 = 1;
pub const SOTTO_PATH_CONVERTED: u32 = 2;
pub const SOTTO_PATH_VOLUME: u32 = 4;
pub const SOTTO_PATH_SAME_VOLUME: u32 = 8;
pub const SOTTO_PATH_EQUALISER: u32 = 16;
pub const SOTTO_PATH_CROSSFADE: u32 = 32;
pub const SOTTO_PATH_RESAMPLED: u32 = 64;
pub const SOTTO_PATH_CHANNELS: u32 = 128;
pub const SOTTO_PATH_FEWER_BITS: u32 = 256;
pub const SOTTO_PATH_MIXER: u32 = 512;
pub const SOTTO_PATH_DAMAGED: u32 = 1024;
pub const SOTTO_PATH_NOT_KNOWN: u32 = 2048;
pub const SOTTO_PATH_DOP: u32 = 4096;
pub const SOTTO_PATH_FROM_DSD: u32 = 8192;
pub const SOTTO_PATH_DSD_REFUSED: u32 = 16384;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_path {
    pub file: sotto_format,
    pub rate: u32,
    pub bits: u32,
    pub channels: u32,
    pub steps: u32,
    pub exact: i32,
}
pub const SOTTO_WAIT: i32 = 0;
pub const SOTTO_READY: i32 = 1;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_picture {
    pub width: u32,
    pub height: u32,
    pub rgba: *const u8,
    pub held: *mut c_void,
}
pub const SOTTO_BACKDROP_SIDE: u32 = 96;
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_look {
    pub fill: u32,
    pub line: u32,
    pub text: u32,
    pub on_fill: u32,
    pub opacity: f32,
    pub backdrop: [u8; 36864],
}
#[repr(C)]
#[derive(Clone, Copy)]
pub struct sotto_lyrics {
    pub count: u32,
    pub timed: i32,
    pub times: *const u32,
    pub lines: *const *const c_char,
}

unsafe extern "C" {
    pub fn sotto_layout() -> u32;
    pub fn sotto_problem_text(problem: i32) -> *const c_char;
    pub fn sotto_open(config: *const sotto_config, out: *mut *mut sotto) -> i32;
    pub fn sotto_close(s: *mut sotto);
    pub fn sotto_rest(s: *mut sotto);
    pub fn sotto_measure(s: *mut sotto, allowed: i32);
    pub fn sotto_pump(s: *mut sotto, budget: i32) -> i32;
    pub fn sotto_http_head(s: *mut sotto, id: u64, status: i32, headers: *const *const c_char);
    pub fn sotto_http_body(s: *mut sotto, id: u64, bytes: *const c_void, size: usize);
    pub fn sotto_http_done(s: *mut sotto, id: u64, problem: i32);
    pub fn sotto_next_event(s: *mut sotto, out: *mut sotto_event) -> i32;
    pub fn sotto_get_source(s: *mut sotto, out: *mut sotto_source);
    pub fn sotto_use_files(s: *mut sotto) -> i32;
    pub fn sotto_use_server(s: *mut sotto, r#type: u32) -> i32;
    pub fn sotto_get_known(s: *mut sotto, r#type: u32, out: *mut sotto_source) -> i32;
    pub fn sotto_folder_count(s: *mut sotto) -> u32;
    pub fn sotto_folder(s: *mut sotto, index: u32) -> *const c_char;
    pub fn sotto_add_folder(s: *mut sotto, path: *const c_char) -> i32;
    pub fn sotto_remove_folder(s: *mut sotto, path: *const c_char) -> i32;
    pub fn sotto_scan(s: *mut sotto, thorough: i32) -> i32;
    pub fn sotto_get_scan(s: *mut sotto, out: *mut sotto_scan_state);
    pub fn sotto_sign_in(s: *mut sotto, r#type: u32, address: *const c_char, user: *const c_char, password: *const c_char) -> i32;
    pub fn sotto_cancel_sign_in(s: *mut sotto);
    pub fn sotto_sign_out(s: *mut sotto, r#type: u32);
    pub fn sotto_get_sign_in(s: *mut sotto, out: *mut sotto_sign_in_state);
    pub fn sotto_free_list(list: *mut sotto_list);
    pub fn sotto_get_list(s: *mut sotto, what: u32, of: u32, id: sotto_id, sort: u32, filter: u32, find: *const c_char) -> *mut sotto_list;
    pub fn sotto_most_played(s: *mut sotto, artist: sotto_id, limit: u32) -> *mut sotto_list;
    pub fn sotto_similar(s: *mut sotto, kind: u32, id: sotto_id, limit: u32) -> *mut sotto_list;
    pub fn sotto_length_of(s: *mut sotto, tracks: *const sotto_id, count: u32) -> u64;
    pub fn sotto_get_marks(s: *mut sotto, kind: u32, ids: *const sotto_id, count: u32, sort: u32, out: *mut sotto_mark, most: u32) -> u32;
    pub fn sotto_codec_name(codec: u32) -> *const c_char;
    pub fn sotto_get_tracks(s: *mut sotto, ids: *const sotto_id, count: u32, out: *mut sotto_track) -> u32;
    pub fn sotto_get_albums(s: *mut sotto, ids: *const sotto_id, count: u32, out: *mut sotto_album) -> u32;
    pub fn sotto_get_artists(s: *mut sotto, ids: *const sotto_id, count: u32, out: *mut sotto_artist) -> u32;
    pub fn sotto_get_playlists(s: *mut sotto, ids: *const sotto_id, count: u32, out: *mut sotto_playlist) -> u32;
    pub fn sotto_get_tiles(s: *mut sotto, kind: u32, ids: *const sotto_id, count: u32, out: *mut sotto_tile) -> u32;
    pub fn sotto_get_rows(s: *mut sotto, kinds: *const u8, ids: *const sotto_id, count: u32, out: *mut sotto_row) -> u32;
    pub fn sotto_track_path(s: *mut sotto, track: sotto_id) -> *const c_char;
    pub fn sotto_search(s: *mut sotto, text: *const c_char, limit: u32) -> *mut sotto_results;
    pub fn sotto_free_results(results: *mut sotto_results);
    pub fn sotto_highlight(text: *const c_char, query: *const c_char, pairs: *mut u32, most: u32) -> u32;
    pub fn sotto_remember_search(s: *mut sotto, kind: u32, id: sotto_id);
    pub fn sotto_recent_searches(s: *mut sotto) -> *mut sotto_list;
    pub fn sotto_forget_search(s: *mut sotto, kind: u32, id: sotto_id) -> u32;
    pub fn sotto_undo(s: *mut sotto, change: u32) -> i32;
    pub fn sotto_like(s: *mut sotto, kind: u32, id: sotto_id, liked: i32) -> u32;
    pub fn sotto_new_playlist(s: *mut sotto, title: *const c_char) -> sotto_id;
    pub fn sotto_rename_playlist(s: *mut sotto, playlist: sotto_id, title: *const c_char) -> u32;
    pub fn sotto_delete_playlist(s: *mut sotto, playlist: sotto_id) -> u32;
    pub fn sotto_playlist_add(s: *mut sotto, playlist: sotto_id, kind: u32, id: sotto_id) -> u32;
    pub fn sotto_playlist_remove(s: *mut sotto, playlist: sotto_id, index: u32, count: u32) -> u32;
    pub fn sotto_playlist_move(s: *mut sotto, playlist: sotto_id, from: u32, to: u32) -> u32;
    pub fn sotto_pins(s: *mut sotto) -> *mut sotto_list;
    pub fn sotto_pin(s: *mut sotto, kind: u32, id: sotto_id, pinned: i32) -> u32;
    pub fn sotto_move_pin(s: *mut sotto, from: u32, to: u32) -> u32;
    pub fn sotto_recent(s: *mut sotto, limit: u32) -> *mut sotto_list;
    pub fn sotto_home(s: *mut sotto, section: u32, limit: u32) -> *mut sotto_list;
    pub fn sotto_get_home_order(s: *mut sotto, section: *mut u8, shown: *mut u8);
    pub fn sotto_set_home_order(s: *mut sotto, section: *const u8, shown: *const u8);
    pub fn sotto_download(s: *mut sotto, kind: u32, id: sotto_id, keep: i32) -> u32;
    pub fn sotto_get_download(s: *mut sotto, kind: u32, id: sotto_id, out: *mut sotto_download_state);
    pub fn sotto_get_note(s: *mut sotto, key: *const c_char) -> *const c_char;
    pub fn sotto_set_note(s: *mut sotto, key: *const c_char, value: *const c_char);
    pub fn sotto_play(s: *mut sotto, kind: u32, id: sotto_id, start: u32, shuffle: i32) -> i32;
    pub fn sotto_play_tracks(s: *mut sotto, tracks: *const sotto_id, count: u32, start: u32, shuffle: i32, from: u32, from_id: sotto_id) -> i32;
    pub fn sotto_play_next(s: *mut sotto, kind: u32, id: sotto_id) -> u32;
    pub fn sotto_play_last(s: *mut sotto, kind: u32, id: sotto_id) -> u32;
    pub fn sotto_set_playing(s: *mut sotto, playing: i32);
    pub fn sotto_next(s: *mut sotto);
    pub fn sotto_previous(s: *mut sotto);
    pub fn sotto_seek(s: *mut sotto, position: u32);
    pub fn sotto_set_repeat(s: *mut sotto, repeat: u32);
    pub fn sotto_set_shuffle(s: *mut sotto, shuffle: i32);
    pub fn sotto_get_player(s: *mut sotto, out: *mut sotto_player);
    pub fn sotto_now() -> f64;
    pub fn sotto_get_queue(s: *mut sotto) -> *mut sotto_queue;
    pub fn sotto_free_queue(queue: *mut sotto_queue);
    pub fn sotto_queue_go(s: *mut sotto, entry: u32);
    pub fn sotto_queue_remove(s: *mut sotto, entry: u32) -> u32;
    pub fn sotto_queue_move(s: *mut sotto, entry: u32, before: u32) -> u32;
    pub fn sotto_queue_clear(s: *mut sotto) -> u32;
    pub fn sotto_output_count(s: *mut sotto) -> u32;
    pub fn sotto_get_output(s: *mut sotto, index: u32, out: *mut sotto_output) -> i32;
    pub fn sotto_use_output(s: *mut sotto, id: *const c_char) -> i32;
    pub fn sotto_set_volume(s: *mut sotto, volume: f32);
    pub fn sotto_set_muted(s: *mut sotto, muted: i32);
    pub fn sotto_get_equaliser(s: *mut sotto, db: *mut f32);
    pub fn sotto_set_equaliser(s: *mut sotto, db: *const f32);
    pub fn sotto_get_sound(s: *mut sotto, out: *mut sotto_sound);
    pub fn sotto_set_sound(s: *mut sotto, sound: *const sotto_sound);
    pub fn sotto_set_metered(s: *mut sotto, metered: i32);
    pub fn sotto_set_dsd(s: *mut sotto, output: *const c_char, how: u32) -> i32;
    pub fn sotto_get_dsd(s: *mut sotto, output: *const c_char) -> u32;
    pub fn sotto_get_path(s: *mut sotto, out: *mut sotto_path);
    pub fn sotto_get_cover(s: *mut sotto, cover: sotto_id, side: u32, out: *mut sotto_picture) -> i32;
    pub fn sotto_free_picture(picture: *mut sotto_picture);
    pub fn sotto_cover_file(s: *mut sotto, cover: sotto_id, side: u32, out: *mut *const c_char) -> i32;
    pub fn sotto_get_look(s: *mut sotto, cover: sotto_id, light: i32, out: *mut sotto_look) -> i32;
    pub fn sotto_get_lyrics(s: *mut sotto, track: sotto_id, out: *mut sotto_lyrics) -> i32;
}
