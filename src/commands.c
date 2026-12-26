#include "nino.h"
#include <string.h>

const char *const rule_names[] = {"System reports", "Sound controls", "Brightness", "Open documents", "Copy, move and trash"};
const char *const folder_names[] = {"Documents", "Downloads", "Desktop"};
static const char *const keys[] = {"reports", "sound", "light", "view", "files"};
static const char *const choices[] = {"deny", "ask", "allow"};

static char *config_path(void) {
    return g_build_filename(g_get_user_config_dir(), "nino-assistant", "settings.ini", NULL);
}

Settings settings_load(void) {
    Settings s = {{ALLOW, ALLOW, ALLOW, ASK, ASK}, true};
    g_autoptr(GKeyFile) k = g_key_file_new();
    g_autofree char *path = config_path();
    if (!g_file_test(path, G_FILE_TEST_EXISTS)) return s;
    if (!g_key_file_load_from_file(k, path, G_KEY_FILE_NONE, NULL)) return (Settings){0};
    for (int i = 0; i < NRULES; i++) {
        g_autofree char *v = g_key_file_get_string(k, "access", keys[i], NULL);
        s.rules[i] = BLOCK;
        for (int j = 0; j <= ALLOW; j++) if (!g_strcmp0(v, choices[j])) s.rules[i] = j;
    }
    s.speech = g_key_file_get_boolean(k, "audio", "speak", NULL);
    return s;
}

bool settings_save(const Settings *s, GError **error) {
    g_autoptr(GKeyFile) k = g_key_file_new();
    for (int i = 0; i < NRULES; i++)
        g_key_file_set_string(k, "access", keys[i], choices[s->rules[i]]);
    g_key_file_set_boolean(k, "audio", "speak", s->speech);
    g_autofree char *path = config_path();
    g_autofree char *dir = g_path_get_dirname(path);
    if (g_mkdir_with_parents(dir, 0700)) {
        g_set_error(error,G_FILE_ERROR,g_file_error_from_errno(errno),"Cannot save preferences. %s",g_strerror(errno));
        return false;
    }
    return g_key_file_save_to_file(k, path, error);
}

Rule permission(const Settings *s, Action a) {
    switch (a.kind) {
    case MEMORY: case CPU: return s->rules[REPORTS];
    case VOLUME: case MUTE: return s->rules[SOUND];
    case BRIGHTNESS: case MONITOR: return s->rules[LIGHT];
    case OPEN: return s->rules[VIEW];
    case COPY: case CUT: case PASTE: case MOVE: case TRASH:
        return s->rules[WRITE_FILES] == BLOCK ? BLOCK : ASK;
    default: return ALLOW;
    }
}

static int number(char *s) {
    const char *units[] = {"zero","one","two","three","four","five","six","seven","eight","nine",
                           "ten","eleven","twelve","thirteen","fourteen","fifteen","sixteen",
                           "seventeen","eighteen","nineteen"};
    const char *tens[] = {"","","twenty","thirty","forty","fifty","sixty","seventy","eighty","ninety"};
    g_strstrip(s);
    if (!*s) return -1;
    if (strspn(s,"0123456789") == strlen(s) && strlen(s) <= 3) return atoi(s);
    if (!strcmp(s,"one hundred") || !strcmp(s,"a hundred")) return 100;
    for (int i = 0; i < 20; ++i) if (!strcmp(s, units[i])) return i;
    for (int i = 2; i < 10; ++i) {
        if (!strcmp(s, tens[i])) return i * 10;
        size_t len = strlen(tens[i]);
        if (g_str_has_prefix(s, tens[i]) && (s[len]==' ' || s[len]=='-'))
            for (int j = 1; j < 10; ++j) if (!strcmp(s+len+1,units[j])) return i * 10 + j;
    }
    return -1;
}

static Kind resource(const char *s) {
    return strstr(s, "cpu") || strstr(s, "processor") ? CPU : MEMORY;
}

static Folder folder(const char *str) {
    for (int i = 0; i < NDIRS; ++i) if (!g_ascii_strcasecmp(str, folder_names[i])) return i;
    return NDIRS;
}

#define FOLDERS "(documents|downloads|desktop)"
#define TARGET "(volume|sound|brightness|screen brightness|display brightness|monitor brightness|external brightness)"
#define AMOUNT "([a-z0-9 -]+?)(?: ?%| percent)?"

static Kind target(const char *s) {
    if (strstr(s,"monitor") || strstr(s,"external")) return MONITOR;
    if (strstr(s,"brightness")) return BRIGHTNESS;
    return VOLUME;
}

static bool control(const char *s, Action *a) {
    g_autoptr(GMatchInfo) m = NULL;
    if (g_regex_match_simple("^(un)?mute( (the )?(sound|audio|volume|speakers))?$",s,0,0)) {
        a->kind = MUTE; a->change = SET; a->amount = *s == 'm'; return true;
    }
    if (g_regex_match_simple("^((what is|what's|check|show|tell me|get) )?((the|my|current) )?" TARGET "( level)?$",s,0,0)) {
        a->kind = target(s); return true;
    }
    if (g_regex_match_simple("^(volume|brightness) (up|down)$", s, 0, 0)) {
        a->kind = target(s); a->change = ADD; a->amount = strstr(s,"up") ? 10 : -10; return true;
    }
    if (g_regex_match_simple("^(turn (it )?(up|down)|louder|quieter|brighter|dimmer)$",s,0,0)) {
        a->kind = strstr(s,"brighter") || strstr(s,"dimmer") ? BRIGHTNESS : VOLUME;
        a->change = ADD;
        a->amount = strstr(s,"down") || strstr(s,"quieter") || strstr(s,"dimmer") ? -10 : 10;
        return true;
    }
    const char *expr = "^(?:(set|change|turn|increase|raise|decrease|reduce|lower|turn up|turn down) )?"
        "(?:(?:the|my) )?" TARGET "(?: level)?(?: (up|down))?(?: (to|by|at))?(?: " AMOUNT ")?$";
    g_autoptr(GRegex) re = g_regex_new(expr, 0, 0, NULL);
    if (!g_regex_match(re,s,0,&m)) return false;
    g_autofree char *verb = g_match_info_fetch(m,1);
    g_autofree char *item = g_match_info_fetch(m,2);
    g_autofree char *direction = g_match_info_fetch(m,3);
    g_autofree char *prep = g_match_info_fetch(m,4);
    g_autofree char *amt = g_match_info_fetch(m,5);
    int sign = 0;
    if (!strcmp(verb,"raise") || !strcmp(verb,"increase") || !strcmp(verb,"turn up")) sign = 1;
    if (!strcmp(verb,"lower") || !strcmp(verb,"decrease") || !strcmp(verb,"reduce") || !strcmp(verb,"turn down")) sign = -1;
    if (*direction) {
        if (sign || (*verb && strcmp(verb,"turn"))) { a->kind = UNKNOWN; return true; }
        sign = !strcmp(direction,"up") ? 1 : -1;
    }
    int value = !*amt && sign && !*prep ? 10 : number(amt);
    if (value < 0 || value > 100 || (!sign && !strcmp(prep,"by"))) {
        a->kind = UNKNOWN; return true;
    }
    a->kind = target(item);
    a->change = sign && strcmp(prep, "to") && strcmp(prep, "at") ? ADD : SET;
    a->amount = a->change == ADD ? value * sign : value;
    return true;
}

static bool file_command(const char *s, Action *a) {
    if (g_regex_match_simple("^close( (the )?(file|preview|document))?$",s,0,0)) {
        a->kind = CLOSE; return true;
    }
    if (g_str_has_prefix(s,"close ") && strchr(s+6,'.') && strlen(s+6)<sizeof a->name) {
        a->kind = CLOSE;
        g_strlcpy(a->name,s+6,sizeof a->name);
        return true;
    }
    g_autoptr(GMatchInfo) m = NULL;
    g_autoptr(GRegex) paste = g_regex_new("^paste (?:(?:in|into|to) )?" FOLDERS "$",0,0,NULL);
    if (g_regex_match(paste,s,0,&m)) {
        g_autofree char *dest = g_match_info_fetch(m,1);
        a->kind = PASTE; a->to = folder(dest); return true;
    }
    g_clear_pointer(&m, g_match_info_free);
    g_autoptr(GRegex) file = g_regex_new("^(open|copy|cut|move|trash|delete) (?:(?:the )?file )?"
        "(.+?)(?: (?:from|in) " FOLDERS ")?(?: (?:to|into) " FOLDERS ")?$",0,0,NULL);
    if (!g_regex_match(file,s,0,&m)) return false;
    g_autofree char *verb = g_match_info_fetch(m,1);
    g_autofree char *name = g_match_info_fetch(m,2);
    g_autofree char *from = g_match_info_fetch(m,3);
    g_autofree char *to = g_match_info_fetch(m,4);
    g_auto(GStrv) words = g_strsplit(name," dot ",-1);
    g_autofree char *joined = g_strjoinv(".", words);
    a->from = folder(from);
    a->to = folder(to);
    a->kind = !strcmp(verb,"copy") ? COPY : !strcmp(verb,"cut") ? CUT :
              !strcmp(verb,"move") ? MOVE : !strcmp(verb,"open") ? OPEN : TRASH;
    if (strlen(joined) >= sizeof a->name || !*joined || *joined == '.' ||
        strpbrk(joined, "/\\\n\r\t") || strstr(joined,"..") || strstr(joined," and ") ||
        (a->kind == MOVE && !*to) || (*to && a->kind != MOVE && a->kind != COPY)) {
        a->kind = UNKNOWN;
    } else g_strlcpy(a->name,joined,sizeof a->name);
    return true;
}

Action parse_action(const char *text) {
    Action a = {.kind=CHAT, .from=NDIRS, .to=NDIRS};
    if (!text || !*text || strlen(text) > 2048 || !g_utf8_validate(text,-1,NULL)) {
        a.kind = UNKNOWN; return a;
    }
    g_autofree char *lower = g_utf8_strdown(text, -1);
    g_auto(GStrv) parts = g_strsplit(lower,"’",-1);
    g_autofree char *normalized = g_strjoinv("'",parts);
    char *s = g_strstrip(normalized);
    size_t n = strlen(s);
    while (n && strchr(".?!", s[n-1])) s[--n] = 0;
    const char *prefix[] = {"hey nino, ","hey nino ","nino, ","nino ","could you ","can you ","would you ","please, ","please "};
    for (size_t i = 0; i < G_N_ELEMENTS(prefix); ++i)
        if (g_str_has_prefix(s, prefix[i])) s += strlen(prefix[i]);
    if (g_str_has_suffix(s, " please")) s[strlen(s)-7] = 0;
    g_strstrip(s);
    if (!*s) { a.kind=UNKNOWN; return a; }
    if (!strcmp(s,"help") || !strcmp(s,"what can you do")) { a.kind=HELP; return a; }
    if (g_regex_match_simple("^(what time is it|what('s| is) the time|time|current time|tell me the time)$",s,0,0)) {
        a.kind=TIME_NOW; return a;
    }
    if (g_regex_match_simple("^(?:(?:show|check|tell me|show me) )?(?:(?:my|the|current|system|top) )?"
        "(?:cpu|processor|ram|memory)(?: (?:use|usage|consumption|hogs|status))?$|"
        "^(?:what(?:'s| is| app is| process is)|which (?:app|process) is) (?:using|eating|taking|consuming)"
        " (?:(?:up|the|most|my|all|of) )*(cpu|processor|memory|ram)(?: right now)?$|"
        "^how much (?:memory|ram|cpu) (?:is (?:in use|available|free|being used)|am i using|do i have)$",s,0,0)) {
        a.kind=resource(s); return a;
    }
    g_autoptr(GRegex) app = g_regex_new("^(?:how much (?:cpu|ram|memory) is ([a-z0-9._-]+) using|"
        "(?:show |check )?(?:cpu|ram|memory)(?: usage)? (?:for|of) ([a-z0-9._-]+))$",0,0,NULL);
    g_autoptr(GMatchInfo) m = NULL;
    if (g_regex_match(app,s,0,&m)) {
        g_autofree char *name = g_match_info_fetch(m,1);
        g_autofree char *other = g_match_info_fetch(m,2);
        g_strlcpy(a.name,*name ? name : other,sizeof a.name);
        a.kind=resource(s); return a;
    }
    if (control(s,&a) || file_command(s,&a)) return a;
    return a;
}
