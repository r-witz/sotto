// Made from include/sotto.h by tool/generate.dart. The names are those of C.
// No call is a leaf: some call the host on the same thread, which posts to the isolate.
// ignore_for_file: camel_case_types, constant_identifier_names, non_constant_identifier_names
@DefaultAsset('package:sotto/sotto.dart')
library;

import 'dart:ffi';

const SOTTO_LAYOUT = 2819422134;

final class sotto extends Opaque {}

final class sotto_request extends Struct {
  @Uint64()
  external int id;
  external Pointer<Char> method;
  external Pointer<Char> url;
  external Pointer<Pointer<Char>> headers;
  external Pointer<Void> body;
  @Size()
  external int body_size;
  @Int32()
  external int background;
}

final class sotto_files extends Struct {
  external Pointer<Void> list;
  external Pointer<Void> open;
  external Pointer<Void> read;
  external Pointer<Void> close;
}

final class sotto_host extends Struct {
  external Pointer<Void> user;
  external Pointer<Void> wake;
  external Pointer<Void> http;
  external Pointer<Void> http_cancel;
  external Pointer<Void> http_now;
  external Pointer<sotto_files> files;
  external Pointer<Void> secret_get;
  external Pointer<Void> secret_set;
}

final class sotto_config extends Struct {
  @Uint32()
  external int layout;
  external Pointer<Char> data_folder;
  external Pointer<Char> cache_folder;
  external Pointer<Char> device_name;
  external Pointer<sotto_host> host;
  @Int32()
  external int manual;
  @Int32()
  external int threads;
  @Int32()
  external int silent;
  @Uint64()
  external int cache_bytes;
  @Uint64()
  external int picture_memory;
}

final class sotto_event extends Struct {
  @Int32()
  external int type;
  @Int32()
  external int problem;
  @Uint32()
  external int kind;
  @Uint32()
  external int id;
}

final class sotto_source extends Struct {
  @Uint32()
  external int type;
  external Pointer<Char> name;
  external Pointer<Char> address;
  external Pointer<Char> user;
  @Int32()
  external int can_download;
  @Int32()
  external int can_choose_quality;
  @Int32()
  external int saves_albums;
  @Int32()
  external int connected;
}

final class sotto_scan_state extends Struct {
  @Int32()
  external int running;
  @Uint32()
  external int done;
  @Uint32()
  external int total;
  @Uint32()
  external int added;
  @Uint32()
  external int changed;
  @Uint32()
  external int removed;
  @Uint32()
  external int unreadable;
  @Int32()
  external int problem;
}

final class sotto_sign_in_state extends Struct {
  @Uint32()
  external int type;
  @Int32()
  external int running;
  @Int32()
  external int problem;
  external Pointer<Char> code;
  external Pointer<Char> link;
}

final class sotto_list extends Struct {
  @Uint32()
  external int kind;
  @Uint32()
  external int count;
  external Pointer<Uint32> ids;
  external Pointer<Uint8> kinds;
}

final class sotto_mark extends Struct {
  @Uint32()
  external int index;
  @Uint32()
  external int value;
}

final class sotto_format extends Struct {
  @Uint32()
  external int codec;
  @Uint32()
  external int rate;
  @Uint32()
  external int bits;
  @Uint32()
  external int channels;
  @Uint32()
  external int kbps;
  @Int32()
  external int lossless;
}

final class sotto_track extends Struct {
  @Uint32()
  external int id;
  @Uint32()
  external int album;
  @Uint32()
  external int artist;
  @Uint32()
  external int cover;
  external Pointer<Char> title;
  external Pointer<Char> artist_name;
  external Pointer<Char> album_title;
  @Uint32()
  external int length;
  @Uint32()
  external int disc;
  @Uint32()
  external int number;
  @Uint32()
  external int year;
  @Uint32()
  external int plays;
  @Int32()
  external int liked;
  @Int32()
  external int here;
  @Int32()
  external int gone;
  external sotto_format format;
}

final class sotto_album extends Struct {
  @Uint32()
  external int id;
  @Uint32()
  external int artist;
  @Uint32()
  external int cover;
  external Pointer<Char> title;
  external Pointer<Char> artist_name;
  external Pointer<Char> genre;
  external Pointer<Char> label;
  @Uint32()
  external int year;
  @Uint32()
  external int tracks;
  @Uint32()
  external int discs;
  @Int32()
  external int several_artists;
  @Uint64()
  external int length;
  @Int64()
  external int added;
  @Int32()
  external int liked;
  @Int32()
  external int here;
  external sotto_format format;
}

final class sotto_artist extends Struct {
  @Uint32()
  external int id;
  @Uint32()
  external int cover;
  external Pointer<Char> name;
  external Pointer<Char> genres;
  @Uint32()
  external int albums;
  @Uint32()
  external int tracks;
}

final class sotto_playlist extends Struct {
  @Uint32()
  external int id;
  external Pointer<Char> title;
  @Uint32()
  external int tracks;
  @Uint64()
  external int length;
  @Uint32()
  external int covers;
  @Array(6)
  external Array<Uint32> cover;
  @Int32()
  external int can_edit;
}

final class sotto_tile extends Struct {
  @Uint32()
  external int kind;
  @Uint32()
  external int id;
  external Pointer<Char> name;
  @Uint32()
  external int albums;
  @Uint32()
  external int cover;
}

final class sotto_row extends Struct {
  @Uint32()
  external int kind;
  @Uint32()
  external int id;
  @Uint32()
  external int cover;
  @Uint32()
  external int count;
  @Int32()
  external int several_artists;
  external Pointer<Char> title;
  external Pointer<Char> subtitle;
  @Int64()
  external int played;
}

final class sotto_results extends Struct {
  @Uint32()
  external int best_kind;
  @Uint32()
  external int best;
  external sotto_list tracks;
  external sotto_list albums;
  external sotto_list artists;
  external sotto_list playlists;
  external Pointer<Uint32> matches;
  external sotto_list lyrics;
  external Pointer<Uint32> lines;
  external Pointer<Pointer<Char>> texts;
  external Pointer<Uint32> times;
}

final class sotto_download_state extends Struct {
  @Uint32()
  external int tracks;
  @Uint32()
  external int done;
  @Uint64()
  external int bytes;
  @Uint64()
  external int bytes_done;
  @Int32()
  external int running;
  @Int32()
  external int problem;
  @Int32()
  external int waiting;
}

final class sotto_player extends Struct {
  @Int32()
  external int playing;
  @Int32()
  external int waiting;
  @Uint32()
  external int track;
  @Uint32()
  external int entry;
  @Uint32()
  external int length;
  @Double()
  external double position;
  @Double()
  external double at;
  @Float()
  external double volume;
  @Int32()
  external int muted;
  @Uint32()
  external int repeat;
  @Int32()
  external int shuffle;
  @Int32()
  external int can_next;
  @Int32()
  external int can_previous;
  @Uint32()
  external int from_kind;
  @Uint32()
  external int from;
}

final class sotto_queue extends Struct {
  @Uint32()
  external int count;
  @Uint32()
  external int current;
  external Pointer<Uint32> tracks;
  external Pointer<Uint32> entries;
}

final class sotto_output extends Struct {
  external Pointer<Char> id;
  external Pointer<Char> name;
  @Int32()
  external int in_use;
  @Int32()
  external int present;
  @Int32()
  external int is_default;
  @Int32()
  external int can_direct;
  @Uint32()
  external int rate;
  @Uint32()
  external int bits;
  @Uint32()
  external int type;
}

final class sotto_sound extends Struct {
  @Int32()
  external int same_volume;
  @Uint32()
  external int crossfade;
  @Uint32()
  external int quality;
  @Uint32()
  external int quality_mobile;
  @Int32()
  external int direct;
}

final class sotto_path extends Struct {
  external sotto_format file;
  @Uint32()
  external int rate;
  @Uint32()
  external int bits;
  @Uint32()
  external int channels;
  @Uint32()
  external int steps;
  @Int32()
  external int exact;
}

final class sotto_picture extends Struct {
  @Uint32()
  external int width;
  @Uint32()
  external int height;
  external Pointer<Uint8> rgba;
  external Pointer<Void> held;
}

final class sotto_look extends Struct {
  @Uint32()
  external int fill;
  @Uint32()
  external int line;
  @Uint32()
  external int text;
  @Uint32()
  external int on_fill;
  @Float()
  external double opacity;
  @Array(36864)
  external Array<Uint8> backdrop;
}

final class sotto_lyrics extends Struct {
  @Uint32()
  external int count;
  @Int32()
  external int timed;
  external Pointer<Uint32> times;
  external Pointer<Pointer<Char>> lines;
}

@Native<Uint32 Function()>()
external int sotto_layout();
@Native<Pointer<Char> Function(Int32)>()
external Pointer<Char> sotto_problem_text(int problem);
@Native<Int32 Function(Pointer<sotto_config>, Pointer<Pointer<sotto>>)>()
external int sotto_open(Pointer<sotto_config> config, Pointer<Pointer<sotto>> out);
@Native<Void Function(Pointer<sotto>)>()
external void sotto_close(Pointer<sotto> s);
@Native<Void Function(Pointer<sotto>)>()
external void sotto_rest(Pointer<sotto> s);
@Native<Void Function(Pointer<sotto>, Int32)>()
external void sotto_measure(Pointer<sotto> s, int allowed);
@Native<Int32 Function(Pointer<sotto>, Int32)>()
external int sotto_pump(Pointer<sotto> s, int budget);
@Native<Void Function(Pointer<sotto>, Uint64, Int32, Pointer<Pointer<Char>>)>()
external void sotto_http_head(Pointer<sotto> s, int id, int status, Pointer<Pointer<Char>> headers);
@Native<Void Function(Pointer<sotto>, Uint64, Pointer<Void>, Size)>()
external void sotto_http_body(Pointer<sotto> s, int id, Pointer<Void> bytes, int size);
@Native<Void Function(Pointer<sotto>, Uint64, Int32)>()
external void sotto_http_done(Pointer<sotto> s, int id, int problem);
@Native<Int32 Function(Pointer<sotto>, Pointer<sotto_event>)>()
external int sotto_next_event(Pointer<sotto> s, Pointer<sotto_event> out);
@Native<Void Function(Pointer<sotto>, Pointer<sotto_source>)>()
external void sotto_get_source(Pointer<sotto> s, Pointer<sotto_source> out);
@Native<Int32 Function(Pointer<sotto>)>()
external int sotto_use_files(Pointer<sotto> s);
@Native<Int32 Function(Pointer<sotto>, Uint32)>()
external int sotto_use_server(Pointer<sotto> s, int type);
@Native<Int32 Function(Pointer<sotto>, Uint32, Pointer<sotto_source>)>()
external int sotto_get_known(Pointer<sotto> s, int type, Pointer<sotto_source> out);
@Native<Uint32 Function(Pointer<sotto>)>()
external int sotto_folder_count(Pointer<sotto> s);
@Native<Pointer<Char> Function(Pointer<sotto>, Uint32)>()
external Pointer<Char> sotto_folder(Pointer<sotto> s, int index);
@Native<Int32 Function(Pointer<sotto>, Pointer<Char>)>()
external int sotto_add_folder(Pointer<sotto> s, Pointer<Char> path);
@Native<Int32 Function(Pointer<sotto>, Pointer<Char>)>()
external int sotto_remove_folder(Pointer<sotto> s, Pointer<Char> path);
@Native<Int32 Function(Pointer<sotto>, Int32)>()
external int sotto_scan(Pointer<sotto> s, int thorough);
@Native<Void Function(Pointer<sotto>, Pointer<sotto_scan_state>)>()
external void sotto_get_scan(Pointer<sotto> s, Pointer<sotto_scan_state> out);
@Native<Int32 Function(Pointer<sotto>, Uint32, Pointer<Char>, Pointer<Char>, Pointer<Char>)>()
external int sotto_sign_in(Pointer<sotto> s, int type, Pointer<Char> address, Pointer<Char> user, Pointer<Char> password);
@Native<Void Function(Pointer<sotto>)>()
external void sotto_cancel_sign_in(Pointer<sotto> s);
@Native<Void Function(Pointer<sotto>, Uint32)>()
external void sotto_sign_out(Pointer<sotto> s, int type);
@Native<Void Function(Pointer<sotto>, Pointer<sotto_sign_in_state>)>()
external void sotto_get_sign_in(Pointer<sotto> s, Pointer<sotto_sign_in_state> out);
@Native<Void Function(Pointer<sotto_list>)>()
external void sotto_free_list(Pointer<sotto_list> list);
@Native<Pointer<sotto_list> Function(Pointer<sotto>, Uint32, Uint32, Uint32, Uint32, Uint32, Pointer<Char>)>()
external Pointer<sotto_list> sotto_get_list(Pointer<sotto> s, int what, int of, int id, int sort, int filter, Pointer<Char> find);
@Native<Pointer<sotto_list> Function(Pointer<sotto>, Uint32, Uint32)>()
external Pointer<sotto_list> sotto_most_played(Pointer<sotto> s, int artist, int limit);
@Native<Pointer<sotto_list> Function(Pointer<sotto>, Uint32, Uint32, Uint32)>()
external Pointer<sotto_list> sotto_similar(Pointer<sotto> s, int kind, int id, int limit);
@Native<Uint64 Function(Pointer<sotto>, Pointer<Uint32>, Uint32)>()
external int sotto_length_of(Pointer<sotto> s, Pointer<Uint32> tracks, int count);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Pointer<Uint32>, Uint32, Uint32, Pointer<sotto_mark>, Uint32)>()
external int sotto_get_marks(Pointer<sotto> s, int kind, Pointer<Uint32> ids, int count, int sort, Pointer<sotto_mark> out, int most);
@Native<Pointer<Char> Function(Uint32)>()
external Pointer<Char> sotto_codec_name(int codec);
@Native<Uint32 Function(Pointer<sotto>, Pointer<Uint32>, Uint32, Pointer<sotto_track>)>()
external int sotto_get_tracks(Pointer<sotto> s, Pointer<Uint32> ids, int count, Pointer<sotto_track> out);
@Native<Uint32 Function(Pointer<sotto>, Pointer<Uint32>, Uint32, Pointer<sotto_album>)>()
external int sotto_get_albums(Pointer<sotto> s, Pointer<Uint32> ids, int count, Pointer<sotto_album> out);
@Native<Uint32 Function(Pointer<sotto>, Pointer<Uint32>, Uint32, Pointer<sotto_artist>)>()
external int sotto_get_artists(Pointer<sotto> s, Pointer<Uint32> ids, int count, Pointer<sotto_artist> out);
@Native<Uint32 Function(Pointer<sotto>, Pointer<Uint32>, Uint32, Pointer<sotto_playlist>)>()
external int sotto_get_playlists(Pointer<sotto> s, Pointer<Uint32> ids, int count, Pointer<sotto_playlist> out);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Pointer<Uint32>, Uint32, Pointer<sotto_tile>)>()
external int sotto_get_tiles(Pointer<sotto> s, int kind, Pointer<Uint32> ids, int count, Pointer<sotto_tile> out);
@Native<Uint32 Function(Pointer<sotto>, Pointer<Uint8>, Pointer<Uint32>, Uint32, Pointer<sotto_row>)>()
external int sotto_get_rows(Pointer<sotto> s, Pointer<Uint8> kinds, Pointer<Uint32> ids, int count, Pointer<sotto_row> out);
@Native<Pointer<Char> Function(Pointer<sotto>, Uint32)>()
external Pointer<Char> sotto_track_path(Pointer<sotto> s, int track);
@Native<Pointer<sotto_results> Function(Pointer<sotto>, Pointer<Char>, Uint32)>()
external Pointer<sotto_results> sotto_search(Pointer<sotto> s, Pointer<Char> text, int limit);
@Native<Void Function(Pointer<sotto_results>)>()
external void sotto_free_results(Pointer<sotto_results> results);
@Native<Uint32 Function(Pointer<Char>, Pointer<Char>, Pointer<Uint32>, Uint32)>()
external int sotto_highlight(Pointer<Char> text, Pointer<Char> query, Pointer<Uint32> pairs, int most);
@Native<Void Function(Pointer<sotto>, Uint32, Uint32)>()
external void sotto_remember_search(Pointer<sotto> s, int kind, int id);
@Native<Pointer<sotto_list> Function(Pointer<sotto>)>()
external Pointer<sotto_list> sotto_recent_searches(Pointer<sotto> s);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32)>()
external int sotto_forget_search(Pointer<sotto> s, int kind, int id);
@Native<Int32 Function(Pointer<sotto>, Uint32)>()
external int sotto_undo(Pointer<sotto> s, int change);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32, Int32)>()
external int sotto_like(Pointer<sotto> s, int kind, int id, int liked);
@Native<Uint32 Function(Pointer<sotto>, Pointer<Char>)>()
external int sotto_new_playlist(Pointer<sotto> s, Pointer<Char> title);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Pointer<Char>)>()
external int sotto_rename_playlist(Pointer<sotto> s, int playlist, Pointer<Char> title);
@Native<Uint32 Function(Pointer<sotto>, Uint32)>()
external int sotto_delete_playlist(Pointer<sotto> s, int playlist);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32, Uint32)>()
external int sotto_playlist_add(Pointer<sotto> s, int playlist, int kind, int id);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32, Uint32)>()
external int sotto_playlist_remove(Pointer<sotto> s, int playlist, int index, int count);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32, Uint32)>()
external int sotto_playlist_move(Pointer<sotto> s, int playlist, int from, int to);
@Native<Pointer<sotto_list> Function(Pointer<sotto>)>()
external Pointer<sotto_list> sotto_pins(Pointer<sotto> s);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32, Int32)>()
external int sotto_pin(Pointer<sotto> s, int kind, int id, int pinned);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32)>()
external int sotto_move_pin(Pointer<sotto> s, int from, int to);
@Native<Pointer<sotto_list> Function(Pointer<sotto>, Uint32)>()
external Pointer<sotto_list> sotto_recent(Pointer<sotto> s, int limit);
@Native<Pointer<sotto_list> Function(Pointer<sotto>, Uint32, Uint32)>()
external Pointer<sotto_list> sotto_home(Pointer<sotto> s, int section, int limit);
@Native<Void Function(Pointer<sotto>, Pointer<Uint8>, Pointer<Uint8>)>()
external void sotto_get_home_order(Pointer<sotto> s, Pointer<Uint8> section, Pointer<Uint8> shown);
@Native<Void Function(Pointer<sotto>, Pointer<Uint8>, Pointer<Uint8>)>()
external void sotto_set_home_order(Pointer<sotto> s, Pointer<Uint8> section, Pointer<Uint8> shown);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32, Int32)>()
external int sotto_download(Pointer<sotto> s, int kind, int id, int keep);
@Native<Void Function(Pointer<sotto>, Uint32, Uint32, Pointer<sotto_download_state>)>()
external void sotto_get_download(Pointer<sotto> s, int kind, int id, Pointer<sotto_download_state> out);
@Native<Pointer<Char> Function(Pointer<sotto>, Pointer<Char>)>()
external Pointer<Char> sotto_get_note(Pointer<sotto> s, Pointer<Char> key);
@Native<Void Function(Pointer<sotto>, Pointer<Char>, Pointer<Char>)>()
external void sotto_set_note(Pointer<sotto> s, Pointer<Char> key, Pointer<Char> value);
@Native<Int32 Function(Pointer<sotto>, Uint32, Uint32, Uint32, Int32)>()
external int sotto_play(Pointer<sotto> s, int kind, int id, int start, int shuffle);
@Native<Int32 Function(Pointer<sotto>, Pointer<Uint32>, Uint32, Uint32, Int32, Uint32, Uint32)>()
external int sotto_play_tracks(Pointer<sotto> s, Pointer<Uint32> tracks, int count, int start, int shuffle, int from, int from_id);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32)>()
external int sotto_play_next(Pointer<sotto> s, int kind, int id);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32)>()
external int sotto_play_last(Pointer<sotto> s, int kind, int id);
@Native<Void Function(Pointer<sotto>, Int32)>()
external void sotto_set_playing(Pointer<sotto> s, int playing);
@Native<Void Function(Pointer<sotto>)>()
external void sotto_next(Pointer<sotto> s);
@Native<Void Function(Pointer<sotto>)>()
external void sotto_previous(Pointer<sotto> s);
@Native<Void Function(Pointer<sotto>, Uint32)>()
external void sotto_seek(Pointer<sotto> s, int position);
@Native<Void Function(Pointer<sotto>, Uint32)>()
external void sotto_set_repeat(Pointer<sotto> s, int repeat);
@Native<Void Function(Pointer<sotto>, Int32)>()
external void sotto_set_shuffle(Pointer<sotto> s, int shuffle);
@Native<Void Function(Pointer<sotto>, Pointer<sotto_player>)>()
external void sotto_get_player(Pointer<sotto> s, Pointer<sotto_player> out);
@Native<Double Function()>()
external double sotto_now();
@Native<Pointer<sotto_queue> Function(Pointer<sotto>)>()
external Pointer<sotto_queue> sotto_get_queue(Pointer<sotto> s);
@Native<Void Function(Pointer<sotto_queue>)>()
external void sotto_free_queue(Pointer<sotto_queue> queue);
@Native<Void Function(Pointer<sotto>, Uint32)>()
external void sotto_queue_go(Pointer<sotto> s, int entry);
@Native<Uint32 Function(Pointer<sotto>, Uint32)>()
external int sotto_queue_remove(Pointer<sotto> s, int entry);
@Native<Uint32 Function(Pointer<sotto>, Uint32, Uint32)>()
external int sotto_queue_move(Pointer<sotto> s, int entry, int before);
@Native<Uint32 Function(Pointer<sotto>)>()
external int sotto_queue_clear(Pointer<sotto> s);
@Native<Uint32 Function(Pointer<sotto>)>()
external int sotto_output_count(Pointer<sotto> s);
@Native<Int32 Function(Pointer<sotto>, Uint32, Pointer<sotto_output>)>()
external int sotto_get_output(Pointer<sotto> s, int index, Pointer<sotto_output> out);
@Native<Int32 Function(Pointer<sotto>, Pointer<Char>)>()
external int sotto_use_output(Pointer<sotto> s, Pointer<Char> id);
@Native<Void Function(Pointer<sotto>, Float)>()
external void sotto_set_volume(Pointer<sotto> s, double volume);
@Native<Void Function(Pointer<sotto>, Int32)>()
external void sotto_set_muted(Pointer<sotto> s, int muted);
@Native<Void Function(Pointer<sotto>, Pointer<Float>)>()
external void sotto_get_equaliser(Pointer<sotto> s, Pointer<Float> db);
@Native<Void Function(Pointer<sotto>, Pointer<Float>)>()
external void sotto_set_equaliser(Pointer<sotto> s, Pointer<Float> db);
@Native<Void Function(Pointer<sotto>, Pointer<sotto_sound>)>()
external void sotto_get_sound(Pointer<sotto> s, Pointer<sotto_sound> out);
@Native<Void Function(Pointer<sotto>, Pointer<sotto_sound>)>()
external void sotto_set_sound(Pointer<sotto> s, Pointer<sotto_sound> sound);
@Native<Void Function(Pointer<sotto>, Int32)>()
external void sotto_set_metered(Pointer<sotto> s, int metered);
@Native<Int32 Function(Pointer<sotto>, Pointer<Char>, Uint32)>()
external int sotto_set_dsd(Pointer<sotto> s, Pointer<Char> output, int how);
@Native<Uint32 Function(Pointer<sotto>, Pointer<Char>)>()
external int sotto_get_dsd(Pointer<sotto> s, Pointer<Char> output);
@Native<Void Function(Pointer<sotto>, Pointer<sotto_path>)>()
external void sotto_get_path(Pointer<sotto> s, Pointer<sotto_path> out);
@Native<Int32 Function(Pointer<sotto>, Uint32, Uint32, Pointer<sotto_picture>)>()
external int sotto_get_cover(Pointer<sotto> s, int cover, int side, Pointer<sotto_picture> out);
@Native<Void Function(Pointer<sotto_picture>)>()
external void sotto_free_picture(Pointer<sotto_picture> picture);
@Native<Int32 Function(Pointer<sotto>, Uint32, Uint32, Pointer<Pointer<Char>>)>()
external int sotto_cover_file(Pointer<sotto> s, int cover, int side, Pointer<Pointer<Char>> out);
@Native<Int32 Function(Pointer<sotto>, Uint32, Int32, Pointer<sotto_look>)>()
external int sotto_get_look(Pointer<sotto> s, int cover, int light, Pointer<sotto_look> out);
@Native<Int32 Function(Pointer<sotto>, Uint32, Pointer<sotto_lyrics>)>()
external int sotto_get_lyrics(Pointer<sotto> s, int track, Pointer<sotto_lyrics> out);
