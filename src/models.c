#include "nino.h"
#include <curl/curl.h>
#include <glib/gstdio.h>
#include <fcntl.h>
#include <stdio.h>
#include <unistd.h>
#include <sys/file.h>

typedef struct {
    const char *label, *url, *digest, *name;
    const char *members[5];
    goffset bytes;
} Asset;

static const Asset assets[] = {
    {"Whisper Tiny.en",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/asr-models/" WHISPER ".tar.bz2",
     "2bd6cf965c8bb3e068ef9fa2191387ee63a9dfa2a4e37582a8109641c20005dd", WHISPER,
     {"tiny.en-encoder.int8.onnx", "tiny.en-decoder.int8.onnx", "tiny.en-tokens.txt"}, 118071777},
    {"Kokoro Heart",
     "https://github.com/k2-fsa/sherpa-onnx/releases/download/tts-models/" KOKORO ".tar.bz2",
     "986f8279096a8feeba7debbb229c9d878cb52caed46ad53279b2a0557bf121d7", KOKORO,
     {"model.int8.onnx", "tokens.txt", "voices.bin", "lexicon-us-en.txt"}, 132371493},
    {"LFM2.5 1.2B",
     "https://huggingface.co/LiquidAI/LFM2.5-1.2B-Instruct-GGUF/resolve/"
     "8ed288026e23958ad9dfa92d53ed773a8eee7125/LFM2.5-1.2B-Instruct-Q4_K_M.gguf",
     "b1b3de114215d9507409a662a501a631095a479a419584e8a2ded6304b19b4f5", LFM,
     {NULL}, 730895168}
};

char *model_path(const char *name) {
    return g_build_filename(g_get_user_data_dir(), "nino-assistant", "models", name, NULL);
}

static bool present(const Asset *a) {
    g_autofree char *dir = model_path(a->name);
    struct stat st;
    if (lstat(dir, &st)) return false;
    if (!a->members[0]) return S_ISREG(st.st_mode) && st.st_size == a->bytes;
    if (!S_ISDIR(st.st_mode)) return false;
    for (int j = 0; a->members[j]; ++j) {
        g_autofree char *p = g_build_filename(dir, a->members[j], NULL);
        if (lstat(p, &st) || !S_ISREG(st.st_mode) || !st.st_size) return false;
    }
    return true;
}

bool models_present(void) {
    for (size_t i = 0; i < G_N_ELEMENTS(assets); ++i)
        if (!present(&assets[i])) return false;
    return true;
}

typedef struct {
    FILE *f;
    const Asset *asset;
    Status status;
    GCancellable *cancel;
    GChecksum *sum;
    goffset written;
    int percent;
} Download;

static size_t receive(char *ptr, size_t size, size_t count, void *data) {
    Download *d = data;
    size_t n = count * size;
    if (g_cancellable_is_cancelled(d->cancel) ||
        n > (size_t)(d->asset->bytes - d->written) || fwrite(ptr, 1, n, d->f) != n) return 0;
    g_checksum_update(d->sum, (guchar *)ptr, n);
    d->written += n;
    int pc = (int)(100 * d->written / d->asset->bytes);
    if (pc != d->percent) {
        d->percent = pc;
        g_autofree char *msg = g_strdup_printf("Downloading %s   ·   %d%%", d->asset->label, pc);
        d->status(msg);
    }
    return n;
}

static int progress(void *c, curl_off_t total, curl_off_t now, curl_off_t ut, curl_off_t un) {
    (void)total; (void)now; (void)ut; (void)un;
    return g_cancellable_is_cancelled(c);
}

static bool io_error(GError **error, const char *msg) {
    int code = errno;
    g_set_error(error, G_IO_ERROR, g_io_error_from_errno(code), "%s. %s", msg, g_strerror(code));
    return false;
}

static bool download(const Asset *a, const char *path, Status status,
                     GCancellable *cancel, GError **error) {
    int fd = open(path, O_WRONLY | O_CLOEXEC | O_CREAT | O_EXCL | O_NOFOLLOW, 0600);
    if (fd < 0) return io_error(error, "Could not create the model file");
    FILE *out = fdopen(fd, "wb");
    if (!out) { close(fd); return io_error(error, "Could not write model data"); }
    g_autoptr(GChecksum) sha = g_checksum_new(G_CHECKSUM_SHA256);
    Download d = {out, a, status, cancel, sha, 0, -1};
    CURL *curl = curl_easy_init();
    if (!curl) { fclose(out); g_set_error_literal(error,G_IO_ERROR,G_IO_ERROR_FAILED,"Could not start download"); return false; }
    curl_easy_setopt(curl, CURLOPT_URL, a->url);
    const char *ca = g_getenv("SSL_CERT_FILE");
    if (ca && *ca) curl_easy_setopt(curl, CURLOPT_CAINFO, ca);
    curl_easy_setopt(curl, CURLOPT_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_REDIR_PROTOCOLS_STR, "https");
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_MAXREDIRS, 8L);
    curl_easy_setopt(curl, CURLOPT_FAILONERROR, 1L);
    curl_easy_setopt(curl, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 30L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 512L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 45L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &d);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, progress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, cancel);
    CURLcode rc = curl_easy_perform(curl);
    curl_easy_cleanup(curl);
    int flush = fclose(out);
    if (g_cancellable_set_error_if_cancelled(cancel, error)) return false;
    if (flush) return io_error(error, "Could not finish saving the model");
    if (rc != CURLE_OK || d.written != a->bytes || !g_str_equal(g_checksum_get_string(sha), a->digest)) {
        const char *why = rc == CURLE_OK ? "size or SHA-256 mismatch" : curl_easy_strerror(rc);
        g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "%s download failed (%s). Retry setup.", a->label, why);
        return false;
    }
    return true;
}

// Remove only known assets. Never recurse into an unexpected directory or follow links.
static bool remove_asset(const Asset *a, const char *path) {
    struct stat st;
    if (lstat(path, &st)) return errno == ENOENT;
    if (!S_ISDIR(st.st_mode)) return !unlink(path);
    for (int j = 0; a->members[j]; ++j) {
        g_autofree char *p = g_build_filename(path, a->members[j], NULL);
        if (unlink(p) && errno != ENOENT) return false;
    }
    return !rmdir(path);
}

static bool unpack(const Asset *a, const char *part, const char *stage, GError **error) {
    g_autoptr(GPtrArray) args = g_ptr_array_new_with_free_func(g_free);
    const char *opts[] = {"/usr/bin/tar", "-xjf", part, "--no-same-owner", "--no-same-permissions",
                          "--strip-components=1", "-C", stage, "--", NULL};
    for (int i = 0; opts[i]; ++i) g_ptr_array_add(args, g_strdup(opts[i]));
    for (int i = 0; a->members[i]; ++i)
        g_ptr_array_add(args, g_build_filename(a->name, a->members[i], NULL));
    g_ptr_array_add(args, NULL);
    g_autoptr(GSubprocessLauncher) launch = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_NONE);
    g_subprocess_launcher_unsetenv(launch, "TAR_OPTIONS");
    g_autoptr(GSubprocess) proc = g_subprocess_launcher_spawnv(launch, (const char *const *)args->pdata, error);
    return proc && g_subprocess_wait_check(proc, NULL, error);
}

static int lock_models(const char *dir, GError **error) {
    int fd = open(dir, O_RDONLY | O_CLOEXEC | O_DIRECTORY | O_NOFOLLOW);
    if (fd < 0 || flock(fd, LOCK_EX | LOCK_NB)) {
        if (fd >= 0) close(fd);
        io_error(error, "Cannot lock model folder");
        return -1;
    }
    return fd;
}

bool install_models(Status status, GCancellable *cancel, GError **error) {
    g_autofree char *dir = model_path("");
    if (g_mkdir_with_parents(dir, 0700)) return io_error(error, "Cannot create model folder");
    int lock = lock_models(dir, error);
    if (lock < 0) return false;
    bool ok = true;
    for (size_t i = 0; i < G_N_ELEMENTS(assets) && ok; ++i) {
        const Asset *a = &assets[i];
        if (present(a)) continue;
        g_autofree char *target = model_path(a->name);
        g_autofree char *part = g_strconcat(target, ".part", NULL);
        g_autofree char *stage = g_strconcat(target, ".stage", NULL);
        unlink(part);
        remove_asset(a, stage);
        status("Connecting to the model host…");
        ok = download(a, part, status, cancel, error);
        if (ok && a->members[0]) {
            status("Unpacking verified speech files…");
            ok = mkdir(stage, 0700) ? io_error(error, "Cannot create staging folder") :
                                      unpack(a, part, stage, error);
        }
        if (ok && g_cancellable_set_error_if_cancelled(cancel, error)) ok = false;
        if (ok && (!remove_asset(a, target) || rename(a->members[0] ? stage : part, target)))
            ok = io_error(error, "Cannot install the model");
        unlink(part);
        remove_asset(a, stage);
        if (ok && !present(a)) {
            g_set_error(error, G_IO_ERROR, G_IO_ERROR_FAILED, "Missing files for %s", a->label);
            ok = false;
        }
    }
    close(lock);
    return ok;
}

bool remove_models(GError **error) {
    g_autofree char *dir = model_path("");
    if (!g_file_test(dir, G_FILE_TEST_EXISTS)) return true;
    int fd = lock_models(dir, error);
    if (fd < 0) return false;
    bool ok = true;
    for (size_t i = 0; i < G_N_ELEMENTS(assets); ++i) {
        g_autofree char *target = model_path(assets[i].name);
        g_autofree char *part = g_strconcat(target, ".part", NULL);
        g_autofree char *stage = g_strconcat(target, ".stage", NULL);
        if (!remove_asset(&assets[i], target) || !remove_asset(&assets[i], stage) ||
            (unlink(part) && errno != ENOENT)) {
            ok = io_error(error, "Some model files could not be removed");
            break;
        }
    }
    if (ok) { rmdir(dir); g_autofree char *parent = g_path_get_dirname(dir); rmdir(parent); }
    close(fd);
    return ok;
}
