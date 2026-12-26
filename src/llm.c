#include "nino.h"
#include <llama.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <signal.h>
#include <sys/prctl.h>
#include <unistd.h>

#define CTX 4096
#define BATCH 256
#define OUTPUT 160
#define HISTORY 3

// Keep the GPU context in a private child. Its only API is a line of prompt
// text in, a line of reply text out. No port, shell, or desktop tool access.
typedef struct {
    const char *buffer;
    int layers, total;
    double mib;
    bool foreign;
} Placement;

static void inspect_log(enum ggml_log_level level, const char *s, void *data) {
    Placement *p = data;
    const char *layers = strstr(s, "offloaded ");
    if (layers) sscanf(layers, "offloaded %d/%d", &p->layers, &p->total);
    if (strstr(s, "model buffer size")) {
        char name[64];
        double mib = 0;
        if (sscanf(s, "%*s %63s model buffer size = %lf MiB", name, &mib) != 2 ||
            !p->buffer || strcmp(name, p->buffer)) p->foreign = true;
        else p->mib += mib;
    }
    if (level == GGML_LOG_LEVEL_ERROR || layers || strstr(s, "model buffer size"))
        fputs(s, stderr);
}

static bool decode(struct llama_context *ctx, struct llama_batch_ext *batch,
                   const llama_token *tokens, int n, int position) {
    for (int i = 0; i < n; ) {
        llama_batch_ext_clear(batch);
        int limit = MIN(i + BATCH, n);
        for (; i < limit; ++i) {
            int idx = llama_batch_ext_add_token(batch, 0, tokens[i]);
            llama_pos pos = position + i;
            if (idx < 0 || !llama_batch_ext_set_pos(batch, idx, &pos) ||
                !llama_batch_ext_set_output_logits(batch, idx, i + 1 == n)) return false;
        }
        if (llama_process(ctx, LLAMA_PROCESS_TYPE_DECODE, batch) != 0) return false;
    }
    return true;
}

static char *complete(struct llama_context *ctx, const struct llama_vocab *v, const char *prompt) {
    llama_token tokens[CTX];
    int n = llama_tokenize(v, prompt, (int)strlen(prompt), tokens, CTX - OUTPUT, true, true);
    if (n <= 0) return NULL;
    llama_memory_clear(llama_get_memory(ctx), true);
    struct llama_batch_ext *b = llama_batch_ext_init(ctx);
    if (!b) return NULL;
    struct llama_sampler *sampler = llama_sampler_init_greedy();
    GString *text = g_string_new(NULL);
    bool ok = decode(ctx, b, tokens, n, 0);
    for (int i = 0; ok && i < OUTPUT; ++i) {
        llama_token t = llama_sampler_sample(sampler, ctx, -1);
        if (llama_vocab_is_eog(v, t)) break;
        char piece[1024];
        int len = llama_token_to_piece(v, t, piece, sizeof piece, 0, false);
        if (len < 0) { ok = false; break; }
        g_string_append_len(text, piece, len);
        ok = decode(ctx, b, &t, 1, n + i);
    }
    llama_sampler_free(sampler);
    llama_batch_ext_free(b);
    char *result = ok ? g_utf8_make_valid(text->str, text->len) : NULL;
    g_string_free(text, TRUE);
    return result ? g_strstrip(result) : NULL;
}

static void respond(const char *text) {
    g_autofree char *line = g_base64_encode((const guchar *)text, strlen(text));
    puts(line);
    fflush(stdout);
}

int gpu_worker(void) {
    prctl(PR_SET_PDEATHSIG, SIGTERM);
    // Let Vulkan enumerate only real GPU types. Do not opt into system-memory spill.
    unsetenv("GGML_VK_VISIBLE_DEVICES");
    unsetenv("GGML_VK_ALLOW_SYSMEM_FALLBACK");
    g_autofree char *exe = g_file_read_link("/proc/self/exe", NULL);
    if (!exe) return 1;
    g_autofree char *dir = g_path_get_dirname(exe);
    g_autofree char *cpu = g_build_filename(dir, "lib", "libggml-cpu-x64.so", NULL);
    g_autofree char *vk = g_build_filename(dir, "lib", "libggml-vulkan.so", NULL);
    Placement check = {0};
    llama_log_set(inspect_log, &check);
    if (!ggml_backend_load(cpu) || !ggml_backend_load(vk)) { respond(NO_GPU); return 1; }
    ggml_backend_dev_t devs[2] = {NULL, NULL};
    size_t best = 0;
    for (size_t i = 0; i < ggml_backend_dev_count(); ++i) {
        ggml_backend_dev_t dev = ggml_backend_dev_get(i);
        if (ggml_backend_dev_type(dev) != GGML_BACKEND_DEVICE_TYPE_GPU) continue;
        size_t free_bytes, total;
        ggml_backend_dev_memory(dev, &free_bytes, &total);
        if (!devs[0] || free_bytes > best) { best = free_bytes; devs[0] = dev; }
    }
    if (!devs[0]) { respond(NO_GPU); return 1; }
    llama_backend_init();
    ggml_backend_buffer_type_t buf = ggml_backend_dev_buffer_type(devs[0]);
    check.buffer = ggml_backend_buft_name(buf);
    // n_gpu_layers alone leaves the input embeddings on the host. Override
    // every weight, then verify the pinned backend's actual buffer report.
    struct llama_model_tensor_buft_override overrides[] = {{".*", buf}, {NULL, NULL}};
    struct llama_model_params mp = llama_model_default_params();
    mp.devices = devs;
    mp.split_mode = LLAMA_SPLIT_MODE_NONE;
    mp.main_gpu = 0;
    mp.n_gpu_layers = -1;
    mp.no_host = true;
    mp.use_extra_bufts = false;
    mp.load_mode = LLAMA_LOAD_MODE_NONE;
    mp.lazy_mode = LLAMA_LAZY_MODE_OFF;
    mp.tensor_buft_overrides = overrides;
    g_autofree char *path = model_path(LFM);
    struct llama_model *m = llama_model_load_from_file(path, mp);
    if (!m || check.foreign || check.total <= 0 || check.layers != check.total ||
        check.mib * 1048576.0 + 65536.0 < (double)llama_model_size(m)) {
        respond("LFM could not place all weights in VRAM. Check the Vulkan driver and free GPU memory.");
        if (m) llama_model_free(m);
        llama_backend_free();
        return 1;
    }
    struct llama_context_params cp = llama_context_default_params();
    cp.n_ctx = CTX;
    cp.n_batch = BATCH;
    cp.n_ubatch = BATCH;
    cp.n_seq_max = 1;
    cp.offload_kqv = true;
    cp.op_offload = true;
    cp.n_threads = cp.n_threads_batch = 2;
    struct llama_context *ctx = llama_init_from_model(m, cp);
    if (!ctx) {
        respond("The GPU could not allocate LFM's context. Try freeing some VRAM.");
        llama_model_free(m);
        llama_backend_free();
        return 1;
    }
    g_autofree char *notice = g_strdup_printf("OK %s, %d/%d layers, %.1f MiB of weights",
        ggml_backend_dev_description(devs[0]), check.layers, check.total, check.mib);
    respond(notice);
    char line[65536];
    while (fgets(line, sizeof line, stdin)) {
        gsize len = 0;
        g_autofree guchar *raw = g_base64_decode(line, &len);
        g_autofree char *prompt = g_strndup((const char *)raw, len);
        g_autofree char *response = complete(ctx, llama_model_get_vocab(m), prompt);
        respond(response ? response : "");
    }
    llama_free(ctx);
    llama_model_free(m);
    llama_backend_free();
    return 0;
}

static GSubprocess *worker;
static GDataInputStream *output;
static char *history[HISTORY];

void clear_history(void) {
    for (int i = 0; i < HISTORY; ++i) g_clear_pointer(&history[i], g_free);
}

void model_stop(void) {
    clear_history();
    g_clear_object(&output);
    if (worker) {
        g_subprocess_force_exit(worker);
        g_subprocess_wait(worker, NULL, NULL);
        g_clear_object(&worker);
    }
}

static char *read_reply(GCancellable *cancel, GError **error) {
    g_autofree char *line = g_data_input_stream_read_line(output, NULL, cancel, error);
    if (!line) {
        if (!*error) g_set_error_literal(error,G_IO_ERROR,G_IO_ERROR_FAILED,"GPU worker stopped. Check your driver and available VRAM.");
        return NULL;
    }
    gsize n = 0;
    g_autofree guchar *data = g_base64_decode(line, &n);
    if (!n) {
        g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, "LFM did not return a reply. Clear the conversation and try a shorter request.");
        return NULL;
    }
    return g_utf8_make_valid((char *)data, n);
}

static bool start_worker(GCancellable *cancel, GError **error) {
    if (worker) return true;
    g_autofree char *exe = g_file_read_link("/proc/self/exe", error);
    if (!exe) return false;
    worker = g_subprocess_new(G_SUBPROCESS_FLAGS_STDIN_PIPE | G_SUBPROCESS_FLAGS_STDOUT_PIPE,
                              error, exe, "--gpu-worker", NULL);
    if (!worker) return false;
    output = g_data_input_stream_new(g_subprocess_get_stdout_pipe(worker));
    g_autofree char *hello = read_reply(cancel, error);
    if (!hello || !g_str_has_prefix(hello, "OK ")) {
        if (hello) g_set_error_literal(error, G_IO_ERROR, G_IO_ERROR_FAILED, hello);
        model_stop();
        return false;
    }
    g_printerr("%s\n", hello + 3);
    return true;
}

static char *escape_prompt(const char *s) {
    g_auto(GStrv) parts = g_strsplit(s, "<|", -1);
    return g_strjoinv("< |", parts);
}

char *ask_model(const char *input, GCancellable *cancel, GError **error) {
    if (!start_worker(cancel, error)) return NULL;
    g_autofree char *os = g_get_os_info(G_OS_INFO_KEY_PRETTY_NAME);
    g_autofree char *clean = escape_prompt(input);
    g_autoptr(GString) prompt = g_string_new("<|im_start|>system\n"
        "You are Nino, an offline English voice assistant. Answer briefly, in plain spoken English. "
        "You can explain Linux. You have no live readings, internet access or tools in chat. "
        "Never claim to have performed an action. For desktop actions suggest typing help. ");
    g_string_append_printf(prompt, "The operating system is %s.<|im_end|>\n", os ? os : "Linux");
    for (int i = 0; i < HISTORY; ++i)
        if (history[i]) g_string_append(prompt, history[i]);
    g_autofree char *turn = g_strdup_printf("<|im_start|>user\n%s<|im_end|>\n<|im_start|>assistant\n", clean);
    g_string_append(prompt, turn);
    g_autofree char *data = g_base64_encode((guchar *)prompt->str, prompt->len);
    g_autofree char *line = g_strconcat(data, "\n", NULL);
    GOutputStream *in = g_subprocess_get_stdin_pipe(worker);
    if (!g_output_stream_write_all(in, line, strlen(line), NULL, cancel, error)) {
        model_stop();
        return NULL;
    }
    char *reply = read_reply(cancel, error);
    if (!reply) { model_stop(); return NULL; }
    g_free(history[0]);
    memmove(history, history + 1, sizeof(history[0]) * (HISTORY - 1));
    g_autofree char *safe = escape_prompt(reply);
    history[HISTORY-1] = g_strconcat(turn, safe, "<|im_end|>\n", NULL);
    return reply;
}
