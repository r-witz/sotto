# Sourced by tests/run.sh and fuzz/run.sh. "compile KIND" builds all files of src into $o/all.a and sets $cc, $flags,
# $libs and $o.
cc=${CC:-clang}; ffmpeg=$here/vendor/ffmpeg/out/linux-x86_64
libs="-L$ffmpeg/lib -laeffmpeg -Wl,-rpath,$ffmpeg/lib -lm -ldl -pthread"
# Wuffs calls its functions through pointers of another type. The types differ only in the first parameter, a pointer to
# a struct.
own() { case $1 in */image_wuffs.c) echo -fno-sanitize=function;; esac; }
compile() {
    local f plain=
    case $1 in
        asan) flags="-O1 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer";;
        tsan) flags="-O1 -g -fsanitize=thread";;
        fast) flags="-O2 -g -fsanitize=bounds,signed-integer-overflow,shift -fsanitize-trap=all";; # the checks of a release build
        fuzz) flags="-O2 -g -fsanitize=address,undefined -fno-sanitize-recover=all -fsanitize-coverage=inline-8bit-counters,pc-table -fno-sanitize=vptr,function";;
        quick) flags="-O2 -g -fsanitize=undefined -fsanitize-trap=all -fno-sanitize=alignment,null,object-size,vptr,function -fsanitize-coverage=inline-8bit-counters,pc-table";;
        cover) flags="-O1 -g -fprofile-instr-generate -fcoverage-mapping";;
    esac
    flags="$flags -std=gnu11 -DSO_CURL -DSO_TEST -isystem $here/vendor -isystem $ffmpeg/include"
    # Audio and colours have their own fuzzers (fuzz/audio.sh, fuzz_color.c). In the others they are built fast, without
    # checks.
    case $1 in fuzz|quick|cover) plain="-fno-sanitize=all -fno-sanitize-coverage=inline-8bit-counters,pc-table";; esac
    o=$work/$1; mkdir -p "$o"; rm -f "$o/all.a"
    for f in "$here"/src/*.c; do
        case $f in
            */audio_miniaudio.c) set -- $plain -O2 -w;;
            */audio_*) set -- $plain -O2 -ffp-contract=off -fno-math-errno -Wall -Wextra -Wshadow -Werror -Wno-unused-parameter;;
            */color.c) set -- $plain -O2 -std=c11 -ffp-contract=off -Wall -Wextra -Werror;;
            *) set -- $(own "$f") -Wall -Wextra -Wshadow -Werror;;
        esac
        echo "$f $o/$(basename "$f").o $flags $*"
    done | while read -r f; do set -- $f; [ "$2" -nt "$1" ] && [ -z "$(find "$here/src" "$here/include" -name '*.h' -newer "$2" | head -1)" ] || echo "$f"; done \
      | xargs -r -P "${JOBS:-4}" -L 1 sh -c 'cc=$0; in=$1; out=$2; shift 2; exec $cc -c "$in" -o "$out" "$@"' $cc
    ar rcs "$o/all.a" "$o"/*.o
}
