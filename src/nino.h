#pragma once
#include <gio/gio.h>
#include <stdbool.h>
#include <stdint.h>
#include <sys/stat.h>

#define WHISPER "sherpa-onnx-whisper-tiny.en"
#define KOKORO "kokoro-int8-multi-lang-v1_0"
#define LFM "lfm.gguf"
#define NO_GPU "Chat needs a discrete Vulkan GPU and its driver. Voice and desktop commands still work."
#define RATE 16000
#define MAX_SECONDS 20

typedef enum {
    CHAT, HELP, TIME_NOW, MEMORY, CPU, VOLUME, MUTE, BRIGHTNESS, MONITOR,
    OPEN, CLOSE, COPY, CUT, PASTE, MOVE, TRASH, UNKNOWN
} Kind;
typedef enum { READ, SET, ADD } Change;
typedef enum { DOCUMENTS, DOWNLOADS, DESKTOP, NDIRS } Folder;
typedef struct {
    Kind kind;
    Change change;
    int amount;
    char name[256];
    Folder from, to;
    struct stat identity;
    bool pinned;
} Action;
typedef enum { BLOCK, ASK, ALLOW } Rule;
typedef enum { REPORTS, SOUND, LIGHT, VIEW, WRITE_FILES, NRULES } Group;
typedef struct { Rule rules[NRULES]; bool speech; } Settings;
typedef struct {
    char *dir[NDIRS];
    Action pending;
} Files;
extern const char *const folder_names[NDIRS];
extern const char *const rule_names[NRULES];
Action parse_action(const char *text);
Rule permission(const Settings *s, Action a);
Settings settings_load(void);
bool settings_save(const Settings *s, GError **error);
char *describe(Action a, Files *files);
char *execute(Action a, GCancellable *cancel);
char *usage_report(Action a);
void files_init(Files *files);
void files_free(Files *files);
char *file_prepare(Files *files, Action *a);
char *file_execute(Files *files, Action a, char **preview, GCancellable *cancel);

typedef void (*Status)(const char *message);
char *model_path(const char *name);
bool models_present(void);
bool install_models(Status status, GCancellable *cancel, GError **error);
bool remove_models(GError **error);
char *listen_once(gint *finish, GCancellable *cancel, Status status, GError **error);
bool speak(const char *text, GCancellable *cancel, GError **error);
bool test_speech(void);
void speech_free(void);
char *speakable(const char *text);
int gpu_worker(void);
char *ask_model(const char *input, GCancellable *cancel, GError **error);
void model_stop(void);
void clear_history(void);
int ui_run(void);
