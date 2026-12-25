# Contributing

## Before you send a change

```sh
zig build check                  # compiles for every platform
tests/run.sh WORK                # all tests, with the memory and thread checkers
tests/audio.sh WORK              # if you touched src/audio_*
tests/heard.sh CLI WORK FILE...  # the same: is it really heard?
python3 tools/gen_layout.py      # if you touched sotto.h, then regenerate the bindings
```

A fix comes with a test that fails without it. An input that broke something goes to `tests/crashes/MODULE`.

## Code

- C11 with GNU extensions, compiled by Zig, clang and gcc without warnings.
- 4 spaces, lines of at most 160 characters, `//` comments in plain English that say why, not what.
- Functions that other files use start with `so_`, in `audio.h` with `ae_`, in `color.h` with `color_engine_`.
  Everything else is `static`.
- No global state that changes.
- Every size, count and offset from outside is checked before use, with arithmetic that cannot overflow.
- Every allocation can fail, and the tests make it fail.
- Released builds stop at out-of-bounds indexes, signed overflow and bad shifts. Do not rely on wrapping signed numbers.
- No lock is held while calling out, neither to the host nor to another module.
- Anything the user made, such as likes, playlists and play counts, may never be lost. A change of the file format needs a
  conversion and a new example in `tests/libraries`.

## Performance

A change that is meant to be faster is measured against the version before, in turns, at least ten times. It is kept only if
it is better beyond the noise. Do not write a number in the documentation that was not measured.

## Dependencies

A new one needs a measured reason. Its code goes to `vendor/NAME`, unchanged and with its licence, and is described in
`vendor/README.md`.
