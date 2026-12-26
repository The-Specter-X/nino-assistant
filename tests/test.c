#include "../src/nino.h"
#include <glib/gstdio.h>
#include <unistd.h>
#include <string.h>

static void commands(void) {
    struct { const char *input; Kind kind; Change change; int amount; } cases[] = {
        {"Set the volume to 35%.",VOLUME,SET,35},
        {"Please set my volume to thirty-five percent.",VOLUME,SET,35},
        {"Nino, could you please increase the volume by fifteen percent?",VOLUME,ADD,15},
        {"raise volume to 70",VOLUME,SET,70},
        {"volume down",VOLUME,ADD,-10},
        {"turn up the volume",VOLUME,ADD,10},
        {"set sound to zero",VOLUME,SET,0},
        {"mute",MUTE,SET,1},
        {"unmute the speakers",MUTE,SET,0},
        {"what is the volume?",VOLUME,READ,0},
        {"increase the screen brightness by twenty five percent",BRIGHTNESS,ADD,25},
        {"reduce the brightness by 20%",BRIGHTNESS,ADD,-20},
        {"lower brightness to 20%",BRIGHTNESS,SET,20},
        {"set monitor brightness to 85",MONITOR,SET,85},
        {"brightness",BRIGHTNESS,READ,0},
        {"What is using the most memory?",MEMORY,READ,0},
        {"what's eating my CPU?",CPU,READ,0},
        {"What’s eating my memory?",MEMORY,READ,0},
        {"Close notes.txt",CLOSE,READ,0},
        {"CPU usage",CPU,READ,0},
        {"show ram usage",MEMORY,READ,0},
        {"How much CPU is Firefox using?",CPU,READ,0},
        {"what time is it?",TIME_NOW,READ,0},
        {"what can you do?",HELP,READ,0},
        {"Help",HELP,READ,0},
        {"How does a CPU work?",CHAT,READ,0}
    };
    for (size_t i = 0; i < G_N_ELEMENTS(cases); ++i) {
        g_test_message("%s",cases[i].input);
        Action a=parse_action(cases[i].input);
        g_assert_cmpint(a.kind,==,cases[i].kind);
        g_assert_cmpint(a.change,==,cases[i].change);
        g_assert_cmpint(a.amount,==,cases[i].amount);
    }
    Action a=parse_action("How much memory is Firefox using?");
    g_assert_cmpstr(a.name,==,"firefox");
    g_autofree char *spoken=speakable("Volume is 35%. Memory is 2.5 GiB.");
    g_assert_cmpstr(spoken,==,"Volume is thirty five percent. Memory is two point five gigabytes.");
}

static void rejected(void) {
    const char *phrases[] = {"","  ","never mute","don't turn down my volume","do not delete file notes",
        "type the words delete my file","set volume to 130%", "set volume to -5", "set volume by 90",
        "brightness 12.5%", "set volume to 0; reboot","set volume to fifty or fifteen",
        "Set the volume to 35%. Set the volume to 35%.", "turn up volume down", "mute and delete",
        "please delete /etc/passwd","trash .bashrc","move ../notes.txt to desktop","open ../../secret",
        "copy file report.pdf and delete notes.txt", "move readme", "what if I say mute", "set volume to",
        "volume to eleven hundred", "open hidden/secret", "set volume to 10 and mute", "close all windows"};
    for (size_t i=0; i<G_N_ELEMENTS(phrases); ++i) {
        g_test_message("%s",phrases[i]);
        Action a = parse_action(phrases[i]);
        g_assert_true(a.kind==CHAT || a.kind==UNKNOWN);
    }
}

static void permissions(void) {
    Settings s = settings_load();
    Action a=parse_action("delete file old.txt from downloads");
    g_assert_cmpint(a.kind,==,TRASH);
    g_assert_cmpint(a.from,==,DOWNLOADS);
    g_assert_cmpstr(a.name,==,"old.txt");
    g_assert_cmpint(permission(&s,a),==,ASK);
    s.rules[WRITE_FILES]=ALLOW;
    g_assert_cmpint(permission(&s,a),==,ASK);
    s.rules[WRITE_FILES]=BLOCK; s.speech=false;
    s.rules[SOUND]=ASK;
    g_autoptr(GError) e = NULL;
    g_assert_true(settings_save(&s,&e));
    g_assert_no_error(e);
    s = settings_load();
    g_assert_false(s.speech);
    g_assert_cmpint(permission(&s,a),==,BLOCK);
    g_assert_cmpint(permission(&s,parse_action("mute")),==,ASK);
    g_autofree char *path = g_build_filename(g_get_user_config_dir(),"nino-assistant","settings.ini",NULL);
    g_autofree char *dir = g_path_get_dirname(path);
    g_assert_cmpint(g_unlink(path),==,0);
    g_assert_cmpint(g_rmdir(dir),==,0);
}

static void file_tests(void) {
    Files f={0};
    for (int i=0; i<NDIRS; ++i) {
        f.dir[i]=g_build_filename(g_get_user_data_dir(),folder_names[i],NULL);
        g_assert_cmpint(g_mkdir(f.dir[i],0700),==,0);
    }
    g_autofree char *src=g_build_filename(f.dir[DOCUMENTS],"Notes.TXT",NULL);
    g_autofree char *dst=g_build_filename(f.dir[DOWNLOADS],"Notes.TXT",NULL);
    g_autofree char *link=g_build_filename(f.dir[DOCUMENTS],"trap",NULL);
    g_autofree char *moved=g_build_filename(f.dir[DESKTOP],"Notes.TXT",NULL);
    g_assert_true(g_file_set_contents(src,"keep me",-1,NULL));
    g_assert_cmpint(symlink(src,link),==,0);
    Action a=parse_action("open trap");
    g_autofree char *warning=file_prepare(&f,&a);
    g_assert_nonnull(warning);
    a=parse_action("open notes dot txt from Documents");
    g_assert_cmpint(a.kind,==,OPEN);
    g_assert_null(file_prepare(&f,&a));
    char *preview=NULL;
    g_autofree char *reply=file_execute(&f,a,&preview,NULL);
    g_assert_cmpstr(preview,==,"keep me");
    g_clear_pointer(&preview,g_free);
    a=parse_action("copy notes.txt to downloads");
    g_assert_cmpint(a.to,==,DOWNLOADS);
    g_assert_null(file_prepare(&f,&a));
    g_free(file_execute(&f,a,&preview,NULL));
    g_autofree char *contents=NULL;
    g_assert_true(g_file_get_contents(dst,&contents,NULL,NULL));
    g_assert_cmpstr(contents,==,"keep me");
    a=parse_action("delete notes.txt");
    g_autofree char *ambiguous=file_prepare(&f,&a);
    g_assert_nonnull(ambiguous);
    a=parse_action("cut notes.txt from downloads");
    g_assert_null(file_prepare(&f,&a));
    g_free(file_execute(&f,a,&preview,NULL));
    g_assert_true(g_file_test(dst,G_FILE_TEST_EXISTS));
    a=parse_action("paste into desktop");
    g_assert_null(file_prepare(&f,&a));
    g_assert_cmpint(a.kind,==,MOVE);
    g_free(file_execute(&f,a,&preview,NULL));
    g_assert_false(g_file_test(dst,G_FILE_TEST_EXISTS));
    g_assert_true(g_file_test(moved,G_FILE_TEST_EXISTS));
    a=parse_action("trash notes.txt from desktop");
    g_assert_null(file_prepare(&f,&a));
    g_assert_true(g_file_set_contents(moved,"updated",-1,NULL));
    g_free(file_execute(&f,a,&preview,NULL));
    g_assert_true(g_file_test(moved,G_FILE_TEST_EXISTS));
    a=parse_action("copy notes from documents to downloads");
    g_assert_null(file_prepare(&f,&a));
    g_assert_true(g_file_set_contents(dst,"other",-1,NULL));
    g_free(file_execute(&f,a,&preview,NULL));
    g_autofree char *untouched=NULL;
    g_assert_true(g_file_get_contents(dst,&untouched,NULL,NULL));
    g_assert_cmpstr(untouched,==,"other");
    g_unlink(src); g_unlink(dst); g_unlink(link); g_unlink(moved);
    for (int i=0;i<NDIRS;++i) g_assert_cmpint(g_rmdir(f.dir[i]),==,0);
    files_free(&f);
}

static void removal(void) {
    g_autofree char *dir=model_path("");
    g_autofree char *part=model_path(LFM ".part");
    g_autofree char *other=model_path("foreign.txt");
    g_assert_cmpint(g_mkdir_with_parents(dir,0700),==,0);
    g_assert_true(g_file_set_contents(part,"unfinished",-1,NULL));
    g_assert_true(g_file_set_contents(other,"untouched",-1,NULL));
    g_assert_false(models_present());
    g_assert_true(remove_models(NULL));
    g_assert_false(g_file_test(part,G_FILE_TEST_EXISTS));
    g_assert_true(g_file_test(other,G_FILE_TEST_EXISTS));
    g_unlink(other);
    g_assert_true(remove_models(NULL));
}

int main(int argc, char **argv) {
    g_autofree char *tmp = g_dir_make_tmp("nino-test-XXXXXX",NULL);
    g_assert_nonnull(tmp);
    g_setenv("XDG_CONFIG_HOME",tmp,TRUE);
    g_setenv("XDG_DATA_HOME",tmp,TRUE);
    g_test_init(&argc,&argv,NULL);
    g_assert_cmpstr(g_get_user_data_dir(),==,tmp);
    g_assert_cmpstr(g_get_user_config_dir(),==,tmp);
    g_test_add_func("/nino/commands",commands);
    g_test_add_func("/nino/reject",rejected);
    g_test_add_func("/nino/permissions",permissions);
    g_test_add_func("/nino/files",file_tests);
    g_test_add_func("/nino/remove",removal);
    int rc=g_test_run();
    g_assert_cmpint(g_rmdir(tmp),==,0);
    return rc;
}
