#!/bin/sh
set -eu
mkdir -p build/include build/lib build/cache
cd build
fetch() {
    dest=$1 digest=$2 url=$3
    if ! echo "$digest  $dest" | sha256sum --check --status; then
        curl --fail --location --retry 3 --proto '=https' --proto-redir '=https' "$url" -sS -o "$dest.part"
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
fetch sherpa-onnx-LICENSE cfc7749b96f63bd31c3c42b5c471bf756814053e847c10f3eb003417bc523d30 "$sherpa/LICENSE"
fetch onnxruntime-LICENSE 2f07c72751aed99790b8a4869cf2311df85a860b22ded05fa22803587a48922c https://raw.githubusercontent.com/microsoft/onnxruntime/main/LICENSE
fetch appimage-LICENSE aa154fc9070614bbe7921f89db11efd1dba7a1f3a41685958110e2230f9c0ca1 https://raw.githubusercontent.com/AppImage/type2-runtime/fedfad51acc2860b2916a1eef32ba4a500ff31ef/LICENSE
mkdir -p llama sherpa
tar xzf cache/llama.tar.gz --strip-components=1 -C llama
tar xjf cache/sherpa.tar.bz2 --strip-components=1 -C sherpa
cp -a llama/libllama.so* llama/libggml.so* llama/libggml-base.so* llama/libggml-vulkan.so llama/libggml-cpu-x64.so lib/
cp sherpa/lib/libsherpa-onnx-c-api.so sherpa/lib/libonnxruntime.so lib/
cp llama/LICENSE llama-LICENSE
touch .ready
