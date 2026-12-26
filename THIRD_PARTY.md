# Distribution notes

Nino is a C application. A license for its own source has not been specified by the repository owner. No permission to relicense third-party work is implied.

Both packages include the following native libraries. Full license files are in the package documentation.

| Component | Origin | License |
| --- | --- | --- |
| llama.cpp, ggml and the Vulkan backend | [b13723](https://github.com/ggml-org/llama.cpp/releases/tag/b13723) | MIT, see llama-LICENSE |
| sherpa-onnx C API | [v2.0.4](https://github.com/k2-fsa/sherpa-onnx/releases/tag/v2.0.4) | Apache 2.0, see sherpa-onnx-LICENSE |
| ONNX Runtime | [Microsoft](https://github.com/microsoft/onnxruntime), distributed with sherpa-onnx | MIT, see onnxruntime-LICENSE |
| AppImage type 2 runtime (AppImage only) | [Source and build instructions](https://github.com/AppImage/type2-runtime/tree/fedfad51acc2860b2916a1eef32ba4a500ff31ef) | MIT, see appimage-LICENSE |

The packages contain no model weights. When you select Download models, the application obtains the following files from their publishers or converters. No custom voice is trained.

* [Whisper Tiny.en](https://github.com/openai/whisper) by OpenAI, MIT, [ONNX conversion](https://github.com/k2-fsa/sherpa-onnx/releases/tag/asr-models).
* [Kokoro 82M v1.0 and Heart](https://huggingface.co/hexgrad/Kokoro-82M), Apache 2.0, [ONNX conversion and US lexicon](https://github.com/k2-fsa/sherpa-onnx/releases/tag/tts-models). Nino uses speaker 3 of the bundled voice table.
* [LiquidAI LFM2.5-1.2B-Instruct Q4_K_M](https://huggingface.co/LiquidAI/LFM2.5-1.2B-Instruct-GGUF), [LFM Open License v1.0](https://www.liquid.ai/lfm-license). Check the commercial-use terms if deploying for a business.

The system GTK, GLib, PulseAudio, libcurl, Vulkan and desktop tools are provided by the distribution.
