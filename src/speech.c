#include "nino.h"
#include <c-api.h>
#include <pulse/simple.h>
#include <pulse/error.h>
#include <math.h>
#include <string.h>

// The UI serializes speech, inference and playback. Only the worker touches these.
static const SherpaOnnxOfflineRecognizer *asr;
static const SherpaOnnxOfflineTts *tts;

void speech_free(void) {
    if (asr) SherpaOnnxDestroyOfflineRecognizer(asr);
    if (tts) SherpaOnnxDestroyOfflineTts(tts);
    asr = NULL;
    tts = NULL;
}

static const char *const small[] = {
    "zero", "one", "two", "three", "four", "five", "six", "seven", "eight", "nine",
    "ten", "eleven", "twelve", "thirteen", "fourteen", "fifteen", "sixteen",
    "seventeen", "eighteen", "nineteen"
};
static const char *const tens[] = {
    "", "", "twenty", "thirty", "forty", "fifty", "sixty", "seventy", "eighty", "ninety"
};
static void say_number(GString *s, unsigned v) {
    if (v >= 100) {
        unsigned base = v < 1000 ? 100 : 1000;
        say_number(s, v / base);
        g_string_append(s, base == 100 ? " hundred" : " thousand");
        if (v % base) { g_string_append_c(s, ' '); say_number(s, v % base); }
    } else if (v >= 20) {
        g_string_append(s, tens[v / 10]);
        if (v % 10) g_string_append_printf(s, " %s", small[v % 10]);
    } else g_string_append(s, small[v]);
}

// The US lexicon expects words rather than numbers or unit abbreviations.
char *speakable(const char *text) {
    GString *s = g_string_new(NULL);
    for (const char *p = text; *p; ) {
        if (g_ascii_isdigit(*p)) {
            const char *start = p;
            while (g_ascii_isdigit(*p)) ++p;
            if (p - start > 6) {
                while (start < p) g_string_append_printf(s, "%s ", small[*start++ - '0']);
            } else say_number(s, (unsigned)g_ascii_strtoull(start, NULL, 10));
            if (*p == '.' && g_ascii_isdigit(p[1])) {
                ++p;
                g_string_append(s, " point");
                while (g_ascii_isdigit(*p)) g_string_append_printf(s, " %s", small[*p++ - '0']);
            }
        } else if (*p == '%') { g_string_append(s, " percent"); ++p; }
        else if (g_str_has_prefix(p, "CPU")) { g_string_append(s, "C P U"); p += 3; }
        else if (g_str_has_prefix(p, "GPU")) { g_string_append(s, "G P U"); p += 3; }
        else if (g_str_has_prefix(p, "MiB")) { g_string_append(s, "megabytes"); p += 3; }
        else if (g_str_has_prefix(p, "GiB")) { g_string_append(s, "gigabytes"); p += 3; }
        else if (strchr("*_#<>|/~\x60", *p)) { g_string_append_c(s, ' '); ++p; }
        else g_string_append_c(s, *p++);
    }
    return g_string_free(s, FALSE);
}

static char *transcribe(const float *pcm, int n, int rate) {
    if (!asr) {
        g_autofree char *enc = model_path(WHISPER "/tiny.en-encoder.int8.onnx");
        g_autofree char *dec = model_path(WHISPER "/tiny.en-decoder.int8.onnx");
        g_autofree char *tokens = model_path(WHISPER "/tiny.en-tokens.txt");
        SherpaOnnxOfflineRecognizerConfig config = {0};
        config.feat_config.sample_rate = RATE;
        config.feat_config.feature_dim = 80;
        config.model_config.whisper.encoder = enc;
        config.model_config.whisper.decoder = dec;
        config.model_config.whisper.language = "en";
        config.model_config.whisper.task = "transcribe";
        config.model_config.tokens = tokens;
        config.model_config.num_threads = 3;
        config.model_config.provider = "cpu";
        config.decoding_method = "greedy_search";
        asr = SherpaOnnxCreateOfflineRecognizer(&config);
    }
    if (!asr) return NULL;
    const SherpaOnnxOfflineStream *s = SherpaOnnxCreateOfflineStream(asr);
    if (!s) return NULL;
    SherpaOnnxAcceptWaveformOffline(s, rate, pcm, n);
    SherpaOnnxDecodeOfflineStream(asr, s);
    const SherpaOnnxOfflineRecognizerResult *r = SherpaOnnxGetOfflineStreamResult(s);
    char *text = r && r->text ? g_utf8_make_valid(r->text, -1) : NULL;
    if (r) SherpaOnnxDestroyOfflineRecognizerResult(r);
    SherpaOnnxDestroyOfflineStream(s);
    return text ? g_strstrip(text) : NULL;
}

static const SherpaOnnxGeneratedAudio *generate(const char *text) {
    if (!tts) {
        g_autofree char *model = model_path(KOKORO "/model.int8.onnx");
        g_autofree char *voices = model_path(KOKORO "/voices.bin");
        g_autofree char *tokens = model_path(KOKORO "/tokens.txt");
        g_autofree char *lex = model_path(KOKORO "/lexicon-us-en.txt");
        SherpaOnnxOfflineTtsConfig cfg = {0};
        cfg.model.kokoro = (SherpaOnnxOfflineTtsKokoroModelConfig){
            .model = model, .voices = voices, .tokens = tokens,
            .length_scale = 1.f, .lexicon = lex
        };
        cfg.model.provider = "cpu";
        cfg.model.num_threads = 3;
        cfg.max_num_sentences = 1;
        tts = SherpaOnnxCreateOfflineTts(&cfg);
    }
    if (!tts || SherpaOnnxOfflineTtsNumSpeakers(tts) <= 3) return NULL;
    SherpaOnnxGenerationConfig opts = {.sid = 3, .speed = 1.f, .silence_scale = 1.f};
    return SherpaOnnxOfflineTtsGenerateWithConfig(tts, text, &opts, NULL, NULL);
}

static void pulse_error(GError **error, const char *which, int code) {
    g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s unavailable. %s", which, pa_strerror(code));
}

char *listen_once(gint *finish, GCancellable *cancel, Status status, GError **error) {
    const int frame = RATE / 50;
    g_autofree float *pcm = g_new(float, RATE * MAX_SECONDS);
    const pa_sample_spec spec = {PA_SAMPLE_FLOAT32NE, RATE, 1};
    const pa_buffer_attr attr = {UINT32_MAX, UINT32_MAX, UINT32_MAX, UINT32_MAX, frame * sizeof(float)};
    int code = 0, n = 0, voiced = 0, quiet = 0, begin = -1;
    pa_simple *audio = pa_simple_new(NULL, "Nino", PA_STREAM_RECORD, NULL,
                                    "Voice input", &spec, NULL, &attr, &code);
    if (!audio) { pulse_error(error, "Microphone", code); return NULL; }
    status("Listening…   Click Finish or pause when done.");
    while (n + frame <= RATE * MAX_SECONDS && !g_atomic_int_get(finish) &&
           !g_cancellable_is_cancelled(cancel)) {
        if (pa_simple_read(audio, pcm + n, frame * sizeof(float), &code) < 0) {
            pa_simple_free(audio);
            pulse_error(error, "Microphone", code);
            return NULL;
        }
        double energy = 0;
        for (int i = 0; i < frame; i++) energy += pcm[n+i] * pcm[n+i];
        n += frame;
        if (energy / frame > 0.000025) {
            if (begin < 0) begin = MAX(0,n - 11 * frame);
            ++voiced;
            quiet = 0;
        } else ++quiet;
        if ((voiced >= 7 && quiet >= 55) || (voiced < 7 && n >= 6 * RATE)) break;
    }
    pa_simple_free(audio);
    if (g_cancellable_set_error_if_cancelled(cancel, error)) return NULL;
    if (voiced < 7) {
        g_set_error_literal(error,G_IO_ERROR,G_IO_ERROR_FAILED,"I couldn't hear speech. Check your microphone and try again.");
        return NULL;
    }
    status("Transcribing with Whisper…");
    // Long quiet margins can make Whisper repeat the last sentence.
    int end = n - MAX(0, quiet - 10) * frame;
    char *text = transcribe(pcm + begin, end - begin, RATE);
    if (!text || !*text || *text == '[' || *text == '(') {
        g_free(text);
        g_set_error_literal(error,G_IO_ERROR,G_IO_ERROR_FAILED,"Whisper didn't recognize a request. Try again.");
        return NULL;
    }
    return text;
}

bool speak(const char *text, GCancellable *cancel, GError **error) {
    g_autofree char *spoken = speakable(text);
    const char *start = spoken;
    pa_simple *audio = NULL;
    int code = 0;
    bool ok = true;
    while (*start && ok && !g_cancellable_is_cancelled(cancel)) {
        const char *end = start;
        while (*end && end - start < 240) {
            char c = *end;
            end = g_utf8_next_char(end);
            if (strchr(".!?", c) && (!*end || g_ascii_isspace(*end))) break;
        }
        if (*end && end - start >= 240) {
            const char *space = g_strrstr_len(start, end-start, " ");
            if (space && space > start) end = space;
        }
        g_autofree char *piece = g_strndup(start, end - start);
        start = end;
        while (g_ascii_isspace(*start)) ++start;
        if (!*g_strstrip(piece)) continue;
        const SherpaOnnxGeneratedAudio *wav = generate(piece);
        if (!wav || wav->n <= 0) {
            if (wav) SherpaOnnxDestroyOfflineTtsGeneratedAudio(wav);
            g_set_error_literal(error,G_IO_ERROR,G_IO_ERROR_FAILED,"Kokoro couldn't render this reply.");
            ok = false;
            break;
        }
        if (!audio && !g_cancellable_is_cancelled(cancel)) {
            const pa_sample_spec spec = {PA_SAMPLE_FLOAT32NE, wav->sample_rate, 1};
            const pa_buffer_attr attr = {UINT32_MAX, wav->sample_rate * sizeof(float) / 5,
                                        UINT32_MAX, UINT32_MAX, UINT32_MAX};
            audio = pa_simple_new(NULL, "Nino", PA_STREAM_PLAYBACK, NULL, "Kokoro",
                                  &spec, NULL, &attr, &code);
            if (!audio) { pulse_error(error, "Playback", code); ok = false; }
        }
        for (int pos = 0; ok && pos < wav->n && !g_cancellable_is_cancelled(cancel); pos += 1024) {
            int count = MIN(1024, wav->n - pos);
            if (pa_simple_write(audio, wav->samples + pos, count * sizeof(float), &code) < 0) {
                pulse_error(error, "Playback", code);
                ok = false;
            }
        }
        SherpaOnnxDestroyOfflineTtsGeneratedAudio(wav);
    }
    if (audio) {
        if (g_cancellable_is_cancelled(cancel)) pa_simple_flush(audio, NULL);
        else if (ok && pa_simple_drain(audio, &code) < 0) { pulse_error(error,"Playback", code); ok = false; }
        pa_simple_free(audio);
    }
    return ok && !g_cancellable_is_cancelled(cancel);
}

bool test_speech(void) {
    g_autofree char *prompt = speakable("Set the volume to 35%.");
    const SherpaOnnxGeneratedAudio *wav = generate(prompt);
    if (!wav) return false;
    g_autofree char *heard = transcribe(wav->samples, wav->n, wav->sample_rate);
    g_print("Kokoro af_heart (%d Hz, %.2f s) -> Whisper Tiny.en: %s\n",
            wav->sample_rate, (double)wav->n / wav->sample_rate, heard ? heard : "(no text)");
    SherpaOnnxDestroyOfflineTtsGeneratedAudio(wav);
    return heard && strstr(heard, "volume") && (strstr(heard, "35") || strstr(heard, "thirty"));
}
