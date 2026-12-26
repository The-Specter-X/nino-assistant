#include "nino.h"
#include <curl/curl.h>
#include <locale.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

static void progress(const char *msg) {
    g_printerr("\r%-65s",msg);
}

static int command_line(int argc, char **argv) {
    g_autoptr(GError) error = NULL;
    if (argc == 1) return ui_run();
    const char *opt = argv[1];
    if (!strcmp(opt,"--version")) {
        g_print("Nino %s\n", VERSION);
        return 0;
    }
    if (!strcmp(opt,"--doctor")) {
        g_autofree char *dir = model_path("");
        g_print("Nino %s\nModels %s in %s\n",VERSION,models_present() ? "ready" : "missing",dir);
        const char *names[] = {"pactl","brightnessctl","ddcutil","tar","bzip2"};
        for (size_t i = 0; i < G_N_ELEMENTS(names); ++i) {
            g_autofree char *path = g_build_filename("/usr/bin",names[i],NULL);
            g_print("%s %s\n",names[i],g_file_test(path,G_FILE_TEST_IS_EXECUTABLE) ? "available" : "missing");
        }
        g_print("Run --check-gpu to load LFM and verify placement.\n");
        return 0;
    }
    if (!strcmp(opt,"--setup") || !strcmp(opt,"--remove-models")) {
        bool setup = !strcmp(opt,"--setup");
        bool ok = setup ? install_models(progress,NULL,&error) : remove_models(&error);
        if (!ok) g_printerr("\n%s\n",error->message);
        else g_print("\n%s\n",setup ? "Models ready." : "Model files removed.");
        return ok ? 0 : 1;
    }
    if (!strcmp(opt,"--check-speech")) {
        if (!models_present()) { g_printerr("Run --setup first.\n"); return 1; }
        bool ok = test_speech();
        speech_free();
        return ok ? 0 : 1;
    }
    if (!strcmp(opt,"--check-gpu") || (!strcmp(opt,"--ask") && argc==3)) {
        const char *text = argc == 3 ? argv[2] : "What is the capital of Italy? Reply with only the city.";
        Action a = parse_action(text);
        if (a.kind != CHAT) {
            Settings s = settings_load();
            if ((a.kind != HELP && a.kind != TIME_NOW && a.kind != CPU && a.kind != MEMORY &&
                 a.kind != VOLUME && a.kind != BRIGHTNESS && a.kind != MONITOR) ||
                 a.change != READ || permission(&s,a)!=ALLOW) {
                g_printerr("Use the desktop window for changes, files and permission prompts.\n");
                return 2;
            }
            g_autofree char *result = execute(a,NULL);
            g_print("%s\n",result);
            return 0;
        }
        if (!models_present()) { g_printerr("Run --setup first.\n"); return 1; }
        g_autofree char *answer = ask_model(text,NULL,&error);
        if (answer) g_print("%s\n",answer);
        else g_printerr("%s\n",error->message);
        model_stop();
        return answer ? 0 : 1;
    }
    g_print("Usage: nino-assistant [--version | --setup | --doctor | --check-speech |\n"
            "       --check-gpu | --ask \"question\" | --remove-models]\n"
            "Without arguments, open the desktop window. Setup downloads about 981 MB.\n");
    return strcmp(opt,"--help") ? 2 : 0;
}

int main(int argc, char **argv) {
    umask(0077);
    signal(SIGPIPE,SIG_IGN);
    if (argc == 2 && !strcmp(argv[1],"--gpu-worker")) return gpu_worker();
    setlocale(LC_ALL,"");
    curl_global_init(CURL_GLOBAL_DEFAULT);
    int status = command_line(argc,argv);
    curl_global_cleanup();
    return status;
}
