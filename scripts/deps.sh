#!/bin/sh
set -eu
mkdir -p build/include build/lib build/cache
cd build
fetch() {
    dest=$1 digest=$2 url=$3
    if [ ! -f "$dest" ] || ! echo "$digest  $dest" | sha256sum --check --status; then
        if ! curl -fsSL --retry 5 --retry-delay 2 --proto '=https' --proto-redir '=https' "$url" -o "$dest.part"; then
            case "$url" in
                https://raw.githubusercontent.com/*)
                    relative=${url#https://raw.githubusercontent.com/}
                    project=$(echo "$relative" | cut -d/ -f1-2)
                    tag=$(echo "$relative" | cut -d/ -f3)
                    file=$(echo "$relative" | cut -d/ -f4-)
                    curl -fsSL --retry 5 --retry-delay 2 --proto '=https' --proto-redir '=https' \
                        -H 'Accept: application/vnd.github.raw+json' \
                        "https://api.github.com/repos/$project/contents/$file?ref=$tag" -o "$dest.part"
                    ;;
                *) exit 1 ;;
            esac
        fi
        echo "$digest  $dest.part" | sha256sum -c
        mv "$dest.part" "$dest"
    fi
}
llama=https://raw.githubusercontent.com/ggml-org/llama.cpp/b13723
sherpa=https://raw.githubusercontent.com/k2-fsa/sherpa-onnx/v2.0.4
fetch include/c-api.h 584fab7e0a2e5efc2655fcf181f5949bf2fb506fbec0994c042cdf57b3ed277b "$sherpa/sherpa-onnx/c-api/c-api.h"
fetch include/llama.h 159cbe46419de02dfaafe02d65c22664a25dddfd3653148e7b9886b5ee70e457 "$llama/include/llama.h"
while read -r sha name; do
    fetch "include/$name" "$sha" "$llama/ggml/include/$name"
done <<'HEADERS'
108cb431b4e2c04e1ff1f1f21a8588a019da7d1f24ceca610d0d1ff0e24769fa gguf.h
316279e004cdeb8e6ef78599acb602bf79a8abdf897fed9fd1914808c1518c6e ggml-cpu.h
9c6ae50c00c698b4433166dc2e938863c84245a57ab2db4c99601466d8b80482 ggml-backend.h
08e576b8622d7b44f1c790ff0b64caa986c557e977c350a9e9df999ecd1ac159 ggml.h
d759012aa9a7ec0bc9b23a690d17bb42d56d839b2131d7ac3e65d45f764eac84 ggml-alloc.h
3586de1bc8a934b5c72339e2b6937b0641e8f149b512231e666f67de0736eea2 ggml-opt.h
HEADERS
fetch cache/llama.tar.gz 3aacac48c85a45077219cf5ec8b9b43535c8b0e9257c6d3fb2aa1c512cae65e8 \
    https://github.com/ggml-org/llama.cpp/releases/download/b13723/llama-b13723-bin-ubuntu-vulkan-x64.tar.gz
fetch cache/sherpa.tar.bz2 aa6c181dc00285bb56ad0c9d7dcce77e536d44e265f96cb87da29cc8761ab242 \
    https://github.com/k2-fsa/sherpa-onnx/releases/download/v2.0.4/sherpa-onnx-v2.0.4-linux-x64-shared-lib.tar.bz2
mkdir -p llama sherpa
tar xzf cache/llama.tar.gz --strip-components=1 -C llama
tar xjf cache/sherpa.tar.bz2 --strip-components=1 -C sherpa
cp -a llama/libllama.so* llama/libggml.so* llama/libggml-base.so* llama/libggml-vulkan.so llama/libggml-cpu-x64.so lib/
cp sherpa/lib/libsherpa-onnx-c-api.so sherpa/lib/libonnxruntime.so lib/
cp llama/LICENSE llama-LICENSE
touch .ready
