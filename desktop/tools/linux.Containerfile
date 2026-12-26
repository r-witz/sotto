# Builds the release for Linux on Ubuntu 22.04, so that it runs on every system with glibc 2.35 or newer. From the folder above desktop:
#
#   podman build -t sotto-linux -f desktop/tools/linux.Containerfile desktop/tools
#   podman run --rm -v "$PWD:/source:ro" -v "$PWD/out:/out" sotto-linux
FROM docker.io/library/ubuntu:22.04
RUN apt-get update && apt-get install -y --no-install-recommends build-essential ca-certificates clang curl git libasound2-dev libfontconfig-dev \
    libfreetype-dev libssl-dev libwayland-dev libx11-xcb-dev libxcb1-dev libxkbcommon-x11-dev perl pkg-config python3 xz-utils && rm -rf /var/lib/apt/lists/*
# The name of the user must not be a word that is in the program, because package.sh looks for it there.
RUN useradd -m zz-builder && mkdir /out /work && chown zz-builder /out /work
USER zz-builder
ENV PATH=/home/zz-builder/zig:/home/zz-builder/.cargo/bin:/usr/bin:/bin
RUN curl -fsSL https://sh.rustup.rs | sh -s -- -y --profile minimal --default-toolchain 1.100.1 \
 && mkdir ~/zig && curl -fsSL https://ziglang.org/download/0.17.1/zig-x86_64-linux-0.17.1.tar.xz | tar xJ --strip-components=1 -C ~/zig
# The clang of Ubuntu 22.04 is too old for the library. That of zig is not, and the library is compiled for the same glibc.
RUN printf '#!/bin/bash\nfor a; do shift; case $a in --target=*) ;; *) set -- "$@" "$a" ;; esac; done\nexec zig cc -target x86_64-linux-gnu.2.35 "$@"\n' > ~/zig/clang && chmod +x ~/zig/clang
CMD cp -r /source/LICENSE /work && cp -r /source/backend /source/desktop /work 2>/dev/null; cd /work && rm -rf backend/.zig-cache desktop/target desktop/out \
 && { [ -d backend/vendor/ffmpeg/out/linux-x86_64 ] || (cd backend && tools/ffmpeg.sh linux-x86_64); } \
 && cd desktop && tools/package.sh && cd out && tar czf /out/$(ls).tar.gz *
