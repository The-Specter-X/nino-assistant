#include "nino.h"
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

typedef struct {
    char name[64];
    guint64 start, ticks, rss;
} Process;
typedef struct { double cpu; guint64 rss; int count; } Usage;

static GHashTable *snapshot(void) {
    GHashTable *out = g_hash_table_new_full(g_direct_hash,g_direct_equal,NULL,g_free);
    g_autoptr(GDir) proc = g_dir_open("/proc",0,NULL);
    if (!proc) return out;
    const char *entry;
    while ((entry = g_dir_read_name(proc))) {
        if (!g_ascii_isdigit(entry[0])) continue;
        g_autofree char *path = g_build_filename("/proc",entry,"stat",NULL);
        g_autofree char *stat = NULL;
        if (!g_file_get_contents(path,&stat,NULL,NULL)) continue;
        char *left = strchr(stat,'('), *right = strrchr(stat,')');
        if (!left || !right || right <= left || right[1] != ' ') continue;
        *right = 0;
        // Column 3 starts after the last ')'. comm can itself contain spaces and parentheses.
        g_auto(GStrv) fields = g_strsplit(right+2," ",23);
        if (g_strv_length(fields) < 22) continue;
        Process *p = g_new0(Process,1);
        g_autofree char *valid = g_utf8_make_valid(left+1,-1);
        g_strdelimit(valid,"\r\n\t",' ');
        g_strlcpy(p->name,valid,sizeof p->name);
        p->ticks = g_ascii_strtoull(fields[11],NULL,10) + g_ascii_strtoull(fields[12],NULL,10);
        p->start = g_ascii_strtoull(fields[19],NULL,10);
        p->rss = MAX(0,g_ascii_strtoll(fields[21],NULL,10));
        g_hash_table_insert(out,GINT_TO_POINTER(atoi(entry)),p);
    }
    return out;
}

char *usage_report(Action a) {
    bool cpu = a.kind == CPU;
    gint64 t0 = g_get_monotonic_time();
    g_autoptr(GHashTable) before = cpu ? snapshot() : NULL;
    if (cpu) g_usleep(450000);
    double seconds = MAX(1, g_get_monotonic_time() - t0) / 1e6;
    g_autoptr(GHashTable) after = snapshot();
    g_autoptr(GHashTable) groups = g_hash_table_new_full(g_str_hash,g_str_equal,g_free,g_free);
    long hz = sysconf(_SC_CLK_TCK);
    double page_mib = sysconf(_SC_PAGESIZE) / 1048576.0;
    GHashTableIter iter;
    gpointer key, value;
    g_hash_table_iter_init(&iter, after);
    while (g_hash_table_iter_next(&iter,&key,&value)) {
        Process *p = value;
        if (*a.name && g_ascii_strcasecmp(p->name,a.name)) continue;
        Usage *u = g_hash_table_lookup(groups,p->name);
        if (!u) {
            u = g_new0(Usage,1);
            g_hash_table_insert(groups,g_strdup(p->name),u);
        }
        ++u->count;
        u->rss += p->rss;
        Process *old = cpu ? g_hash_table_lookup(before,key) : NULL;
        if (old && old->start == p->start && p->ticks >= old->ticks)
            u->cpu += 100.0 * (p->ticks - old->ticks) / (hz * seconds);
    }
    Usage *top = NULL;
    const char *name = NULL;
    g_hash_table_iter_init(&iter, groups);
    while (g_hash_table_iter_next(&iter,&key,&value)) {
        Usage *u = value;
        if (!top || (cpu ? u->cpu > top->cpu : u->rss > top->rss)) {
            top = u; name = key;
        }
    }
    if (!top) return *a.name ? g_strdup_printf("I couldn't find a process named %s.",a.name) :
                               g_strdup("I couldn't read the process list.");
    if (cpu && !*a.name && top->cpu == 0) return g_strdup("No visible app used measurable CPU during this sample.");
    g_autoptr(GString) out = g_string_new(NULL);
    if (!cpu && !*a.name) {
        g_autofree char *info = NULL;
        if (g_file_get_contents("/proc/meminfo",&info,NULL,NULL)) {
            const char *total = strstr(info,"MemTotal:"), *avail = strstr(info,"MemAvailable:");
            if (total && avail)
                g_string_append_printf(out,"%.1f GiB of %.1f GiB available. ",
                    g_ascii_strtod(avail+13,NULL)/1048576., g_ascii_strtod(total+9,NULL)/1048576.);
        }
    }
    if (!*a.name) g_string_append(out,cpu ? "Top CPU user: " : "Largest memory user: ");
    g_string_append_printf(out, "%s, %d process%s, ",name,top->count, top->count==1 ? "" : "es");
    if (cpu) g_string_append_printf(out, "%.1f%% CPU where 100%% is one core.",top->cpu);
    else g_string_append_printf(out,"%.0f MiB resident memory. Shared pages may count twice.",top->rss * page_mib);
    return g_string_free(g_steal_pointer(&out),FALSE);
}

// All argv entries are fixed strings, a device from sysfs, or bounded decimal values.
static char *run(const char *const *argv, GCancellable *cancel) {
    if (g_cancellable_is_cancelled(cancel)) return NULL;
    g_autoptr(GSubprocessLauncher) launcher = g_subprocess_launcher_new(
        G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_SILENCE);
    g_subprocess_launcher_setenv(launcher,"LC_ALL","C",TRUE);
    g_autoptr(GSubprocess) child = g_subprocess_launcher_spawnv(launcher,argv,NULL);
    if (!child) return NULL;
    char *result = NULL;
    if (!g_subprocess_communicate_utf8(child,NULL,cancel,&result,NULL,NULL) ||
        !g_subprocess_get_successful(child)) {
        if (g_cancellable_is_cancelled(cancel)) g_subprocess_force_exit(child);
        g_free(result);
        return NULL;
    }
    return result;
}

static int adjust(Action a, int current, int low) {
    return CLAMP(a.change == ADD ? current + a.amount : a.amount, low, 100);
}

static char *pactl(const char *op, const char *value, GCancellable *c) {
    const char *args[] = {"/usr/bin/timeout","4","/usr/bin/pactl",op,"@DEFAULT_SINK@",value,NULL};
    return run(args,c);
}

static int get_volume(GCancellable *c) {
    g_autofree char *v = pactl("get-sink-volume",NULL,c);
    if (!v) return -1;
    char *pc = strchr(v,'%');
    if (!pc || pc == v || !g_ascii_isdigit(pc[-1])) return -1;
    while (pc > v && g_ascii_isdigit(pc[-1])) --pc;
    return atoi(pc);
}

static char *sound(Action a, GCancellable *c) {
    if (a.change != READ) {
        char value[24];
        if (a.kind == MUTE) g_snprintf(value,sizeof value,"%d",a.amount);
        else {
            int current = get_volume(c);
            if (current < 0) return g_strdup("No sound output found. Check PipeWire and pactl.");
            g_snprintf(value,sizeof value,"%d%%",adjust(a,current,0));
        }
        g_autofree char *r = pactl(a.kind==MUTE ? "set-sink-mute" : "set-sink-volume", value, c);
        if (!r) return g_strdup("I couldn't change the audio output.");
    }
    int pc = get_volume(c);
    g_autofree char *mute = pactl("get-sink-mute",NULL,c);
    if (pc < 0 || !mute) return g_strdup("I couldn't read the audio output. Check PipeWire and pactl.");
    return g_strdup_printf("Volume is %d%%. Output is %s.",pc,strstr(mute,"yes") ? "muted" : "unmuted");
}

static int read_sysfs(const char *device, const char *file) {
    g_autofree char *path = g_build_filename("/sys/class/backlight",device,file,NULL);
    g_autofree char *text = NULL;
    if (!g_file_get_contents(path,&text,NULL,NULL)) return -1;
    return atoi(text);
}

static char *panel(Action a, GCancellable *c) {
    g_autoptr(GDir) dir = g_dir_open("/sys/class/backlight",0,NULL);
    const char *device = dir ? g_dir_read_name(dir) : NULL;
    if (!device) return g_strdup("No laptop backlight found. Try monitor brightness for a DDC display.");
    if (g_dir_read_name(dir)) return g_strdup("Several panel backlights are present. I can't safely select one.");
    int maximum = read_sysfs(device,"max_brightness"), level = read_sysfs(device,"brightness");
    if (maximum < 1 || level < 0) return g_strdup("I couldn't read the panel brightness.");
    if (a.change != READ) {
        int pc = adjust(a,(int)lround(100.0 * level / maximum),5);
        guint dest = MAX(1L,lround(maximum * (double)pc / 100));
        g_autoptr(GDBusConnection) bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM,c,NULL);
        g_autoptr(GVariant) result = bus ? g_dbus_connection_call_sync(bus,
            "org.freedesktop.login1", "/org/freedesktop/login1/session/auto",
            "org.freedesktop.login1.Session", "SetBrightness", g_variant_new("(ssu)","backlight",device,dest),
            NULL,G_DBUS_CALL_FLAGS_NONE,3000,c,NULL) : NULL;
        if (!result && !g_cancellable_is_cancelled(c)) {
            g_autofree char *value = g_strdup_printf("%u",dest);
            const char *args[] = {"/usr/bin/timeout","4","/usr/bin/brightnessctl","-d",device,"set",value,NULL};
            g_autofree char *r = run(args,c);
            if (!r) return g_strdup("The desktop denied backlight control. Check your session or brightnessctl access.");
        }
        g_usleep(120000);
        level = read_sysfs(device,"brightness");
    }
    if (level < 0) return g_strdup("I couldn't verify the new brightness.");
    return g_strdup_printf("Screen brightness is %.0f%%.",100.0 * level / maximum);
}

static bool monitor_level(int *level, int *maxval, GCancellable *c) {
    const char *args[] = {"/usr/bin/timeout","8","/usr/bin/ddcutil","--display","1","--terse","getvcp","10",NULL};
    g_autofree char *r = run(args,c);
    char *p = r ? strstr(r,"VCP 10 C ") : NULL;
    return p && sscanf(p,"VCP 10 C %d %d",level,maxval)==2 && *maxval>0 && *level>=0 && *level<=*maxval;
}

static char *monitor(Action a, GCancellable *c) {
    int value, maximum;
    if (!monitor_level(&value,&maximum,c)) return g_strdup("Can't read DDC display 1. Check ddcutil, DDC/CI and I2C access.");
    if (a.change != READ) {
        int target = adjust(a,(int)lround(100.0 * value / maximum),5);
        g_autofree char *arg = g_strdup_printf("%ld", MAX(1L,lround(target * (double)maximum / 100)));
        const char *args[] = {"/usr/bin/timeout","8","/usr/bin/ddcutil","--display","1","setvcp","10",arg,NULL};
        g_autofree char *r = run(args,c);
        if (!r || !monitor_level(&value,&maximum,c)) return g_strdup("I couldn't verify the external monitor brightness.");
    }
    return g_strdup_printf("Monitor 1 brightness is %.0f%%.", 100.0 * value / maximum);
}

char *execute(Action a, GCancellable *cancel) {
    switch (a.kind) {
    case HELP: return g_strdup("Try “What's using the most memory?”, “CPU usage for firefox”, "
        "“Set volume to 35%”, “Lower brightness by 10%”, “Monitor brightness”, "
        "“Open notes dot txt”, “Copy report.pdf to Downloads”, “Cut notes.txt”, "
        "“Paste into Desktop”, or “Trash draft.txt”. Ask a question for local chat.");
    case TIME_NOW: {
        g_autoptr(GDateTime) now = g_date_time_new_now_local();
        return g_date_time_format(now,"It’s %I:%M %p on %A, %B %d.");
    }
    case MEMORY: case CPU: return usage_report(a);
    case VOLUME: case MUTE: return sound(a,cancel);
    case BRIGHTNESS: return panel(a,cancel);
    case MONITOR: return monitor(a,cancel);
    default: return g_strdup("I couldn't match a single command. Try a percentage from 0 to 100, or type help.");
    }
}
