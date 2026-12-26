#include "nino.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

void files_init(Files *files) {
    const GUserDirectory ids[] = {G_USER_DIRECTORY_DOCUMENTS,G_USER_DIRECTORY_DOWNLOAD,G_USER_DIRECTORY_DESKTOP};
    for (int i = 0; i < NDIRS; ++i) {
        const char *path = g_get_user_special_dir(ids[i]);
        g_autofree char *fallback = g_build_filename(g_get_home_dir(),folder_names[i],NULL);
        if (!path) path = fallback;
        g_autofree char *canonical = g_canonicalize_filename(path,NULL);
        if (!strcmp(canonical,g_get_home_dir()) || !strcmp(canonical,"/")) continue;
        files->dir[i] = g_steal_pointer(&canonical);
    }
}

void files_free(Files *files) {
    for (int i = 0; i < NDIRS; ++i) g_clear_pointer(&files->dir[i],g_free);
}

static bool safe_name(const char *s) {
    if (!s || !*s || *s == '.' || strchr(s,'/') || strchr(s,'\\') || !g_utf8_validate(s,-1,NULL)) return false;
    for (; *s; s=g_utf8_next_char(s)) {
        gunichar c = g_utf8_get_char(s);
        if (g_unichar_iscntrl(c) || g_unichar_type(c)==G_UNICODE_FORMAT) return false;
    }
    return true;
}

static bool same_file(const struct stat *a, const struct stat *b) {
    return S_ISREG(b->st_mode) && a->st_dev == b->st_dev && a->st_ino == b->st_ino &&
           a->st_ctim.tv_sec == b->st_ctim.tv_sec && a->st_ctim.tv_nsec == b->st_ctim.tv_nsec;
}

static int open_dir(Files *f, Folder d) {
    if (d >= NDIRS || !f->dir[d]) { errno = ENOENT; return -1; }
    return open(f->dir[d],O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC | O_RDONLY);
}

// Search only direct children. A spoken stem must identify exactly one regular file.
char *file_prepare(Files *files, Action *a) {
    if (a->kind == PASTE) {
        if (!files->pending.pinned) return g_strdup("First copy or cut a file in Nino.");
        Folder to = a->to;
        *a = files->pending;
        a->to = to;
        if (a->kind == CUT) a->kind = MOVE;
    } else {
        if (!safe_name(a->name)) return g_strdup("Use a single visible filename without a path.");
        int matches = 0;
        Action found = *a;
        for (Folder i = 0; i < NDIRS; ++i) {
            if (a->from < NDIRS && a->from != i) continue;
            int fd = open_dir(files,i);
            if (fd < 0) continue;
            DIR *dir = fdopendir(fd);
            if (!dir) { close(fd); continue; }
            struct dirent *entry;
            while ((entry = readdir(dir))) {
                const char *name = entry->d_name;
                if (!safe_name(name)) continue;
                g_autofree char *lower = g_utf8_strdown(name,-1);
                char *dot = strrchr(lower,'.');
                if (dot && !strchr(a->name,'.')) *dot = 0;
                if (strcmp(lower,a->name)) continue;
                struct stat st;
                if (fstatat(fd,name,&st,AT_SYMLINK_NOFOLLOW) || !S_ISREG(st.st_mode)) continue;
                ++matches;
                found.from = i;
                found.identity = st;
                found.pinned = true;
                g_strlcpy(found.name,name,sizeof found.name);
            }
            closedir(dir);
        }
        if (!matches) return g_strdup("No matching regular file in Documents, Downloads or Desktop.");
        if (matches > 1) return g_strdup("Several files match. Include the extension and folder, like “open report.pdf from Downloads”.");
        *a = found;
    }
    if (a->to != NDIRS) {
        int fd = open_dir(files,a->to);
        if (fd < 0) return g_strdup("The destination folder is unavailable.");
        struct stat st;
        bool taken = !fstatat(fd,a->name,&st,AT_SYMLINK_NOFOLLOW) || errno != ENOENT;
        close(fd);
        if (taken) return g_strdup("The destination already exists or can't be checked. I won't overwrite it.");
    }
    return NULL;
}

char *describe(Action a, Files *files) {
    if (a.pinned) {
        const char *verb = a.kind == OPEN ? "Open" : a.kind == TRASH ? "Move to Trash" :
                           a.kind == CUT ? "Select for moving" : a.kind == MOVE ? "Move" :
                           a.to == NDIRS ? "Select for copying" : "Copy";
        if (a.to != NDIRS)
            return g_strdup_printf("%s this file?\n\n%s/%s\n→ %s/%s",verb,files->dir[a.from],
                                   a.name,files->dir[a.to],a.name);
        return g_strdup_printf("%s this file?\n\n%s/%s",verb,files->dir[a.from],a.name);
    }
    if (a.kind == MEMORY || a.kind == CPU)
        return g_strdup_printf("Read %s usage for %s?",a.kind==CPU ? "CPU" : "memory",*a.name ? a.name : "visible processes");
    if (a.kind == MUTE) return g_strdup(a.amount ? "Mute the speakers?" : "Unmute the speakers?");
    const char *target = a.kind == VOLUME ? "volume" : a.kind == MONITOR ? "monitor 1 brightness" : "screen brightness";
    if (a.change == READ) return g_strdup_printf("Read %s?",target);
    if (a.change == ADD) return g_strdup_printf("Change %s by %+d percentage points?",target,a.amount);
    return g_strdup_printf("Set %s to %d%%?",target,MAX(a.kind==VOLUME?0:5,a.amount));
}

static char *copy_file(int source, int dir, const char *name, GCancellable *cancel) {
    int out = openat(dir,name,O_CREAT|O_EXCL|O_WRONLY|O_NOFOLLOW|O_CLOEXEC,0600);
    if (out < 0) return g_strdup_printf("Couldn't create that copy. %s",g_strerror(errno));
    char buf[64*1024];
    int failure = 0;
    while (!failure) {
        if (g_cancellable_is_cancelled(cancel)) { failure = ECANCELED; break; }
        ssize_t n = read(source,buf,sizeof buf);
        if (n == 0) break;
        if (n < 0) {
            if (errno == EINTR) continue;
            failure = errno; break;
        }
        for (ssize_t pos = 0; pos < n; ) {
            ssize_t w = write(out,buf+pos,n-pos);
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) { failure = errno ? errno : EIO; break; }
            pos += w;
        }
    }
    if (!failure && fsync(out)) failure = errno;
    struct stat created, now;
    bool identified = fstat(out,&created)==0;
    if (close(out) && !failure) failure = errno;
    if (!failure) return NULL;
    if (identified && !fstatat(dir,name,&now,AT_SYMLINK_NOFOLLOW) && same_file(&created,&now))
        unlinkat(dir,name,0);
    return g_strdup_printf("The copy failed. %s",g_strerror(failure));
}

static char *open_document(int fd, const struct stat *st, const char *path, char **preview) {
    if (st->st_size <= 1024*1024) {
        g_autofree char *body = g_malloc(st->st_size + 1);
        ssize_t n = read(fd,body,st->st_size);
        if (n == st->st_size && g_utf8_validate(body,n,NULL)) {
            body[n] = 0;
            *preview = g_steal_pointer(&body);
            return g_strdup("Opened a read-only preview. Say close file to dismiss it.");
        }
    }
    // A small allowlist keeps executable launchers, links and scripts out of the desktop launcher.
    g_autoptr(GFile) file = g_file_new_for_path(path);
    g_autoptr(GFileInfo) info = g_file_query_info(file,G_FILE_ATTRIBUTE_STANDARD_CONTENT_TYPE,
                                                G_FILE_QUERY_INFO_NOFOLLOW_SYMLINKS,NULL,NULL);
    const char *mime = info ? g_file_info_get_content_type(info) : NULL;
    if (st->st_mode & 0111 || !mime || (strcmp(mime,"application/pdf") && strcmp(mime,"image/png")
         && strcmp(mime,"image/jpeg") && strcmp(mime,"image/webp")))
        return g_strdup("I can preview UTF-8 text up to 1 MiB or open a PDF, PNG, JPEG or WebP.");
    g_autoptr(GAppInfo) app = g_app_info_get_default_for_type(mime,FALSE);
    GList docs = {.data=file};
    if (!app || !g_app_info_launch(app,&docs,NULL,NULL)) return g_strdup("I couldn't start a document viewer.");
    return g_strdup("Sent the file to your default viewer. Close it in that app.");
}

char *file_execute(Files *files, Action a, char **preview, GCancellable *cancel) {
    if (!a.pinned || a.from >= NDIRS || !safe_name(a.name) || g_cancellable_is_cancelled(cancel))
        return g_strdup("No confirmed file selected.");
    int dir = open_dir(files,a.from);
    int src = dir < 0 ? -1 : openat(dir,a.name,O_NOFOLLOW|O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    struct stat actual;
    if (src < 0 || fstat(src,&actual) || !same_file(&a.identity,&actual)) {
        if (dir >= 0) close(dir);
        if (src >= 0) close(src);
        return g_strdup("That file changed or is no longer available. Ask again.");
    }
    char *result = NULL;
    g_autofree char *path = g_build_filename(files->dir[a.from],a.name,NULL);
    if (a.kind == OPEN) {
        result = open_document(src,&actual,path,preview);
    } else if (a.kind == TRASH) {
        g_autoptr(GFile) file = g_file_new_for_path(path);
        if (g_file_trash(file,cancel,NULL)) result = g_strdup("Moved the file to Trash.");
        else result = g_strdup("Trash is unavailable. The file was not permanently deleted.");
    } else if ((a.kind == COPY || a.kind == CUT) && a.to == NDIRS) {
        files->pending = a;
        result = g_strdup("Selected the file. Say paste into Documents, Desktop or Downloads.");
    } else if ((a.kind == COPY || a.kind == MOVE) && a.to < NDIRS) {
        int dest = open_dir(files,a.to);
        if (dest < 0) result = g_strdup("Destination is unavailable.");
        else {
            if (a.kind == COPY) result = copy_file(src,dest,a.name,cancel);
            else if (renameat2(dir,a.name,dest,a.name,RENAME_NOREPLACE))
                result = g_strdup_printf("Couldn't move the file. %s",g_strerror(errno));
            if (!result) {
                result = g_strdup_printf("%s the file to %s.",a.kind == COPY ? "Copied" : "Moved",folder_names[a.to]);
                files->pending = (Action){0};
            }
            close(dest);
        }
    }
    close(src);
    close(dir);
    return result ? result : g_strdup("That file action isn't supported.");
}
