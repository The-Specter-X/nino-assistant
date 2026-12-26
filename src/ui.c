#include "nino.h"
#include <gtk/gtk.h>
#include <math.h>
#include <string.h>

typedef enum { IDLE, DOWNLOAD, LISTEN, RESOLVE, EXECUTE, GENERATE, SPEAK } Job;
static struct {
    GtkWidget *win, *prefs, *clear, *voice, *voice_image, *entry, *send, *mic, *mic_label;
    GtkWidget *stack, *intro, *chat, *messages, *status, *spinner, *cancel, *setup, *setup_box;
    GtkWidget *preview, *ideas;
    GCancellable *cancelled;
    Settings settings;
    Files files;
    Action action;
    Job job;
    char *text, *document;
    bool installed, closing;
    gint finish;
} ui;

static void start(Job job);
static void submit(const char *text);
static void launch_action(void);
static void update_controls(void);

static GtkWidget *styled(GtkWidget *w, const char *name) {
    gtk_style_context_add_class(gtk_widget_get_style_context(w),name);
    return w;
}

static GtkWidget *label(const char *text, const char *style) {
    GtkWidget *l = gtk_label_new(text);
    gtk_label_set_line_wrap(GTK_LABEL(l),TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(l),PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(l),54);
    return styled(l,style);
}

static GtkWidget *box(GtkOrientation orientation, int spacing) {
    return gtk_box_new(orientation,spacing);
}
static void pack(GtkWidget *parent, GtkWidget *w, bool expand) {
    gtk_box_pack_start(GTK_BOX(parent),w,expand,expand,0);
}
static void margins(GtkWidget *w, int h, int v) {
    gtk_widget_set_margin_start(w,h); gtk_widget_set_margin_end(w,h);
    gtk_widget_set_margin_top(w,v); gtk_widget_set_margin_bottom(w,v);
}

static GtkWidget *icon_button(const char *icon, const char *tip, GCallback cb) {
    GtkWidget *w = gtk_button_new_from_icon_name(icon,GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_tooltip_text(w,tip);
    gtk_button_set_relief(GTK_BUTTON(w),GTK_RELIEF_NONE);
    g_signal_connect(w,"clicked",cb,NULL);
    return w;
}

static gboolean wave(GtkWidget *w, cairo_t *cr, gpointer data) {
    (void)data;
    const int volume[] = {4,9,16,8,24,38,19,12,30,51,70,44,21,32,55,36,16,9,18,11,4};
    double x = gtk_widget_get_allocated_width(w) / 2.0;
    double y = gtk_widget_get_allocated_height(w) / 2.0;
    cairo_set_line_cap(cr,CAIRO_LINE_CAP_ROUND);
    cairo_set_line_width(cr,5);
    for (int i = 0; i < 21; ++i) {
        double opacity = 1.0 - abs(i-10)/13.0;
        cairo_set_source_rgba(cr,0.02,0.55+0.12*i/20.0,0.50+0.16*i/20.0,opacity);
        cairo_move_to(cr,x+9*(i-10),y-volume[i]*.5);
        cairo_line_to(cr,x+9*(i-10),y+volume[i]*.5);
        cairo_stroke(cr);
    }
    return FALSE;
}

static void status(const char *msg) {
    gtk_label_set_text(GTK_LABEL(ui.status),msg);
}
static gboolean deliver_status(gpointer msg) {
    if (ui.job != IDLE && !ui.closing) status(msg);
    return G_SOURCE_REMOVE;
}
static void post_status(const char *msg) {
    g_idle_add_full(G_PRIORITY_DEFAULT,deliver_status,g_strdup(msg),g_free);
}

static void voice_icon(void) {
    gtk_image_set_from_icon_name(GTK_IMAGE(ui.voice_image),
        ui.settings.speech ? "audio-volume-high-symbolic" : "audio-volume-muted-symbolic",GTK_ICON_SIZE_BUTTON);
    gtk_widget_set_tooltip_text(ui.voice,ui.settings.speech ? "Turn spoken replies off" : "Turn spoken replies on");
}
static void save(Settings next) {
    g_autoptr(GError) e = NULL;
    if (settings_save(&next,&e)) ui.settings = next;
    else status(e->message);
    voice_icon();
}
static void toggle_voice(void) {
    Settings next = ui.settings;
    next.speech = !next.speech;
    status(next.speech ? "Spoken replies on" : "Spoken replies off");
    save(next);
}

static bool confirm(const char *message, const char *action) {
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(ui.win),GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,
                                GTK_MESSAGE_QUESTION,GTK_BUTTONS_NONE,"%s",message);
    gtk_dialog_add_buttons(GTK_DIALOG(d),"_Cancel",GTK_RESPONSE_CANCEL,action,GTK_RESPONSE_ACCEPT,NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d),GTK_RESPONSE_CANCEL);
    int response = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return response == GTK_RESPONSE_ACCEPT;
}

static void clear_chat(void) {
    GList *children = gtk_container_get_children(GTK_CONTAINER(ui.messages));
    g_list_free_full(children,(GDestroyNotify)gtk_widget_destroy);
    gtk_stack_set_visible_child(GTK_STACK(ui.stack),ui.intro);
    ui.files.pending = (Action){0};
    g_clear_pointer(&ui.text,g_free);
    clear_history();
    status("Conversation cleared");
    gtk_widget_grab_focus(ui.entry);
}

static void settings(void) {
    GtkWidget *d = gtk_dialog_new_with_buttons("Preferences",GTK_WINDOW(ui.win),
                      GTK_DIALOG_MODAL|GTK_DIALOG_DESTROY_WITH_PARENT,"Cancel",GTK_RESPONSE_CANCEL,
                      "Save",GTK_RESPONSE_OK,NULL);
    gtk_window_set_default_size(GTK_WINDOW(d),450,-1);
    GtkWidget *content = gtk_dialog_get_content_area(GTK_DIALOG(d));
    gtk_box_set_spacing(GTK_BOX(content),13);
    margins(content,20,16);
    GtkWidget *head = label("Permissions","subheading");
    gtk_widget_set_halign(head,GTK_ALIGN_START);
    pack(content,head,false);
    GtkWidget *combos[NRULES];
    for (int i = 0; i < NRULES; i++) {
        GtkWidget *row = box(GTK_ORIENTATION_HORIZONTAL,15);
        GtkWidget *item = label(rule_names[i],"body");
        gtk_widget_set_halign(item,GTK_ALIGN_START);
        pack(row,item,true);
        combos[i] = gtk_combo_box_text_new();
        const char *options[] = {"Deny","Ask first","Allow"};
        for (int j = 0; j <= (i == WRITE_FILES ? ASK : ALLOW); ++j)
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(combos[i]),options[j]);
        gtk_combo_box_set_active(GTK_COMBO_BOX(combos[i]),i==WRITE_FILES ? MIN(ASK,ui.settings.rules[i]) : ui.settings.rules[i]);
        pack(row,combos[i],false);
        pack(content,row,false);
    }
    pack(content,label("Nino looks only in Documents, Downloads and Desktop. File changes always need a click. Delete sends a file to Trash.","dim-label"),false);
    pack(content,gtk_separator_new(GTK_ORIENTATION_HORIZONTAL),false);
    GtkWidget *models = label("Local models","subheading");
    gtk_widget_set_halign(models,GTK_ALIGN_START);
    pack(content,models,false);
    pack(content,label("Whisper Tiny.en and Kokoro Heart use the CPU. LFM2.5 1.2B uses a discrete Vulkan GPU for chat.","dim-label"),false);
    GtkWidget *remove = gtk_button_new_with_label("Remove downloaded models");
    gtk_dialog_add_action_widget(GTK_DIALOG(d),remove,42);
    gtk_widget_show_all(d);
    int response = gtk_dialog_run(GTK_DIALOG(d));
    Settings next = ui.settings;
    for (int i = 0; i < NRULES; i++) next.rules[i] = gtk_combo_box_get_active(GTK_COMBO_BOX(combos[i]));
    gtk_widget_destroy(d);
    if (response == GTK_RESPONSE_OK) {
        save(next);
        if (ui.settings.rules[WRITE_FILES] == BLOCK) ui.files.pending=(Action){0};
    } else if (response == 42 && confirm("Remove the local models for both installations? Your documents and preferences will stay in place.","Remove models")) {
        speech_free();
        model_stop();
        clear_chat();
        g_autoptr(GError) e = NULL;
        bool ok = remove_models(&e);
        ui.installed = models_present();
        update_controls();
        status(ok ? "Local models removed" : e->message);
    }
}

static void scroll_end(GtkWidget *w, GtkAllocation *alloc, gpointer data) {
    (void)w; (void)alloc; (void)data;
    GtkAdjustment *v = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(ui.chat));
    gtk_adjustment_set_value(v,gtk_adjustment_get_upper(v) - gtk_adjustment_get_page_size(v));
}
static void message(const char *who, const char *text) {
    GtkWidget *group = box(GTK_ORIENTATION_VERTICAL,5);
    GtkWidget *name = label(who,!strcmp(who,"You") ? "author" : "assistant");
    gtk_widget_set_halign(name,GTK_ALIGN_START);
    GtkWidget *body = label(text,"message");
    gtk_label_set_xalign(GTK_LABEL(body),0);
    gtk_label_set_selectable(GTK_LABEL(body),TRUE);
    gtk_label_set_max_width_chars(GTK_LABEL(body),64);
    pack(group,name,false);
    pack(group,body,false);
    pack(ui.messages,group,false);
    gtk_widget_show_all(group);
    gtk_stack_set_visible_child(GTK_STACK(ui.stack),ui.chat);
}

static void closed_preview(void) { ui.preview=NULL; }
static void preview(void) {
    if (ui.preview) gtk_widget_destroy(ui.preview);
    ui.preview=gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(ui.preview),ui.action.name);
    gtk_window_set_transient_for(GTK_WINDOW(ui.preview),GTK_WINDOW(ui.win));
    gtk_window_set_default_size(GTK_WINDOW(ui.preview),520,360);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(ui.preview),TRUE);
    g_signal_connect(ui.preview,"destroy",G_CALLBACK(closed_preview),NULL);
    GtkWidget *sw=gtk_scrolled_window_new(NULL,NULL);
    GtkWidget *view=gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view),FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view),GTK_WRAP_WORD_CHAR);
    gtk_text_buffer_set_text(gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)),ui.document,-1);
    margins(view,16,16);
    gtk_container_add(GTK_CONTAINER(sw),view);
    gtk_container_add(GTK_CONTAINER(ui.preview),sw);
    gtk_widget_show_all(ui.preview);
    g_clear_pointer(&ui.document,g_free);
}

static void update_controls(void) {
    bool idle = ui.job == IDLE;
    gtk_widget_set_visible(ui.setup_box,!ui.installed);
    gtk_widget_set_sensitive(ui.setup,idle);
    gtk_widget_set_sensitive(ui.entry,idle);
    gtk_widget_set_sensitive(ui.send,idle);
    gtk_widget_set_sensitive(ui.prefs,idle);
    gtk_widget_set_sensitive(ui.clear,idle);
    gtk_widget_set_sensitive(ui.voice,idle);
    gtk_widget_set_sensitive(ui.ideas,idle);
    gtk_widget_set_sensitive(ui.mic,ui.installed && (idle || ui.job == LISTEN));
    gtk_label_set_text(GTK_LABEL(ui.mic_label),ui.job==LISTEN ? "Finish" : "Talk");
    gtk_widget_set_visible(ui.cancel,!idle);
    gtk_widget_set_visible(ui.spinner,!idle);
    if (idle) { gtk_spinner_stop(GTK_SPINNER(ui.spinner)); gtk_widget_grab_focus(ui.entry); }
    else gtk_spinner_start(GTK_SPINNER(ui.spinner));
}

static void run_job(GTask *task, gpointer source, gpointer user, GCancellable *cancel) {
    (void)source;
    Job job = GPOINTER_TO_INT(user);
    GError *error = NULL;
    char *answer = NULL;
    switch (job) {
    case DOWNLOAD: install_models(post_status,cancel,&error); break;
    case LISTEN: answer=listen_once(&ui.finish,cancel,post_status,&error); break;
    case RESOLVE: answer=file_prepare(&ui.files,&ui.action); break;
    case EXECUTE:
        if (ui.action.pinned) answer=file_execute(&ui.files,ui.action,&ui.document,cancel);
        else answer=execute(ui.action,cancel);
        break;
    case GENERATE: answer=ask_model(ui.text,cancel,&error); break;
    case SPEAK: speak(ui.text,cancel,&error); break;
    default: break;
    }
    if (error) { g_free(answer); g_task_return_error(task,error); }
    else g_task_return_pointer(task,answer,g_free);
}

static void reply(const char *s) {
    message("Nino",s);
    if (ui.installed && ui.settings.speech) {
        g_free(ui.text); ui.text=g_strdup(s);
        start(SPEAK);
    } else status("Ready");
}

static void completed(GObject *source, GAsyncResult *res, gpointer data) {
    (void)source; (void)data;
    g_autoptr(GError) error = NULL;
    g_autofree char *answer = g_task_propagate_pointer(G_TASK(res),&error);
    Job finished = ui.job;
    ui.job = IDLE;
    g_clear_object(&ui.cancelled);
    if (ui.closing) { gtk_main_quit(); return; }
    if (finished == DOWNLOAD) ui.installed = models_present();
    update_controls();
    if (error) {
        g_clear_pointer(&ui.document,g_free);
        if (g_error_matches(error,G_IO_ERROR,G_IO_ERROR_CANCELLED)) status("Stopped");
        else if (finished == GENERATE) { message("Nino",error->message); status("Chat unavailable"); }
        else status(error->message);
        return;
    }
    switch (finished) {
    case DOWNLOAD: status("Models ready   ·   Click Talk to begin"); break;
    case LISTEN: if (answer) submit(answer); break;
    case RESOLVE: if (answer) reply(answer); else launch_action(); break;
    case GENERATE: case EXECUTE:
        if (ui.document) preview();
        if (answer) reply(answer);
        break;
    default: status("Ready"); break;
    }
}

static void start(Job job) {
    static const char *const messages[] = {"Ready","Preparing downloads…","Starting microphone…",
        "Finding the file…","Checking your desktop…","Thinking with LFM2.5…","Speaking with Heart…"};
    ui.job = job;
    ui.cancelled = g_cancellable_new();
    status(messages[job]);
    update_controls();
    g_autoptr(GTask) t = g_task_new(NULL,ui.cancelled,completed,NULL);
    g_task_set_task_data(t,GINT_TO_POINTER(job),NULL);
    g_task_run_in_thread(t,run_job);
}

static void launch_action(void) {
    if (permission(&ui.settings,ui.action) == ASK) {
        g_autofree char *q = describe(ui.action,&ui.files);
        status("Waiting for your confirmation");
        if (!confirm(q,ui.action.kind==TRASH ? "Move to Trash" : "Continue")) { status("Cancelled"); return; }
    }
    start(EXECUTE);
}

static void submit(const char *input) {
    if (ui.job != IDLE || !input || !*input) return;
    g_autofree char *s = g_strdup(input);
    g_strstrip(s);
    if (!*s) return;
    gtk_entry_set_text(GTK_ENTRY(ui.entry),"");
    message("You",s);
    ui.action = parse_action(s);
    if (permission(&ui.settings,ui.action)==BLOCK) {
        reply("This action is turned off in Preferences."); return;
    }
    if (ui.action.kind == CHAT) {
        if (!ui.installed) {
            message("Nino","Chat needs the local models. Select New conversation, then Download models. You can still type help for desktop commands.");
            status("Models required"); return;
        }
        g_free(ui.text); ui.text=g_strdup(s);
        start(GENERATE);
    } else if (ui.action.kind==CLOSE) {
        g_autofree char *title = ui.preview ? g_utf8_strdown(gtk_window_get_title(GTK_WINDOW(ui.preview)),-1) : NULL;
        if (!title) reply("No Nino preview is open. Close other files in their viewer.");
        else if (*ui.action.name && strcmp(title,ui.action.name)) reply("That file isn't open in Nino.");
        else { gtk_widget_destroy(ui.preview); reply("Closed the preview."); }
    } else if (ui.action.kind>=OPEN && ui.action.kind<=TRASH) start(RESOLVE);
    else launch_action();
}
static void send_request(void) { submit(gtk_entry_get_text(GTK_ENTRY(ui.entry))); }
static void suggestion(GtkWidget *w, gpointer data) { (void)w; submit(data); }
static void download(void) { if (ui.job==IDLE) start(DOWNLOAD); }
static void stop(void) {
    if (ui.cancelled) { g_cancellable_cancel(ui.cancelled); status("Stopping…"); }
}
static void mic(void) {
    if (ui.job == LISTEN) {
        g_atomic_int_set(&ui.finish,1);
        gtk_widget_set_sensitive(ui.mic,FALSE);
    } else if (ui.job == IDLE && ui.installed) {
        g_atomic_int_set(&ui.finish,0);
        start(LISTEN);
    }
}
static gboolean key_press(GtkWidget *w,GdkEventKey *key,gpointer data) {
    (void)w; (void)data;
    if (key->keyval == GDK_KEY_Escape && ui.job!=IDLE) { stop(); return TRUE; }
    if ((key->state&GDK_CONTROL_MASK) && key->keyval==GDK_KEY_space) { mic(); return TRUE; }
    return FALSE;
}
static gboolean closing(GtkWidget *w, GdkEvent *e, gpointer data) {
    (void)w; (void)e; (void)data;
    ui.closing=true;
    if (ui.job == IDLE) gtk_main_quit();
    else { stop(); gtk_widget_hide(ui.win); }
    return TRUE;
}

static GtkWidget *centered(const char *text, const char *style) {
    GtkWidget *l=label(text,style);
    gtk_label_set_justify(GTK_LABEL(l), GTK_JUSTIFY_CENTER);
    gtk_widget_set_halign(l,GTK_ALIGN_CENTER);
    return l;
}

static GtkWidget *welcome(void) {
    GtkWidget *page=box(GTK_ORIENTATION_VERTICAL,12);
    gtk_widget_set_valign(page,GTK_ALIGN_CENTER);
    margins(page,24,12);
    GtkWidget *mark=gtk_drawing_area_new();
    gtk_widget_set_size_request(mark,200,92);
    g_signal_connect(mark,"draw",G_CALLBACK(wave),NULL);
    pack(page,mark,false);
    pack(page,centered("How can I help?","headline"),false);
    pack(page,centered("Ask a question or try a desktop command.","subtitle"),false);
    ui.ideas=gtk_grid_new();
    gtk_grid_set_column_homogeneous(GTK_GRID(ui.ideas),TRUE);
    gtk_grid_set_column_spacing(GTK_GRID(ui.ideas),10);
    gtk_grid_set_row_spacing(GTK_GRID(ui.ideas),10);
    gtk_widget_set_halign(ui.ideas,GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(ui.ideas,12);
    const char *ideas[][3] = {
        {"computer-symbolic","Check memory","What is using the most memory?"},
        {"audio-volume-medium-symbolic","Check volume","What is the volume?"},
        {"display-brightness-symbolic","Screen brightness","Screen brightness"},
        {"help-about-symbolic","All commands","Help"}
    };
    for (int i=0; i<4; ++i) {
        GtkWidget *b=styled(gtk_button_new(),"idea");
        GtkWidget *row=box(GTK_ORIENTATION_HORIZONTAL,10);
        pack(row,gtk_image_new_from_icon_name(ideas[i][0],GTK_ICON_SIZE_BUTTON),false);
        pack(row,gtk_label_new(ideas[i][1]),false);
        gtk_container_add(GTK_CONTAINER(b),row);
        g_signal_connect(b,"clicked",G_CALLBACK(suggestion),(gpointer)ideas[i][2]);
        gtk_grid_attach(GTK_GRID(ui.ideas),b,i%2,i/2,1,1);
    }
    pack(page,ui.ideas,false);
    ui.setup_box=box(GTK_ORIENTATION_VERTICAL,8);
    gtk_widget_set_margin_top(ui.setup_box,10);
    ui.setup=styled(gtk_button_new_with_label("Download models  ·  981 MB"),"primary");
    gtk_widget_set_halign(ui.setup,GTK_ALIGN_CENTER);
    g_signal_connect(ui.setup,"clicked",G_CALLBACK(download),NULL);
    pack(ui.setup_box,ui.setup,false);
    GtkWidget *terms = centered("","small");
    gtk_label_set_markup(GTK_LABEL(terms),"Voice and chat need a one-time download from GitHub and\n"
        "Hugging Face. Runs locally after setup.  <a href=\"https://www.liquid.ai/lfm-license\">LFM license</a>");
    pack(ui.setup_box,terms,false);
    pack(page,ui.setup_box,false);
    return page;
}

static GtkWidget *composer(void) {
    GtkWidget *frame = box(GTK_ORIENTATION_VERTICAL,9);
    margins(frame,22,14);
    GtkWidget *row=box(GTK_ORIENTATION_HORIZONTAL,9);
    GtkWidget *line=styled(box(GTK_ORIENTATION_HORIZONTAL,4),"input");
    ui.entry=gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(ui.entry),"Ask Nino…");
    gtk_entry_set_max_length(GTK_ENTRY(ui.entry),512);
    gtk_entry_set_has_frame(GTK_ENTRY(ui.entry),FALSE);
    g_signal_connect(ui.entry,"activate",G_CALLBACK(send_request),NULL);
    ui.send=icon_button("go-up-symbolic","Send request",G_CALLBACK(send_request));
    pack(line,ui.entry,true); pack(line,ui.send,false);
    pack(row,line,true);
    ui.mic=styled(gtk_button_new(),"primary");
    gtk_widget_set_tooltip_text(ui.mic,"Start or finish recording (Ctrl+Space)");
    GtkWidget *group=box(GTK_ORIENTATION_HORIZONTAL,8);
    pack(group,gtk_image_new_from_icon_name("audio-input-microphone-symbolic",GTK_ICON_SIZE_BUTTON),false);
    ui.mic_label=gtk_label_new("Talk");
    pack(group,ui.mic_label,false);
    gtk_container_add(GTK_CONTAINER(ui.mic),group);
    g_signal_connect(ui.mic,"clicked",G_CALLBACK(mic),NULL);
    pack(row,ui.mic,false);
    pack(frame,row,false);
    GtkWidget *footer=box(GTK_ORIENTATION_HORIZONTAL,8);
    gtk_widget_set_size_request(footer,-1,30);
    ui.status=label("Ready","small");
    gtk_label_set_xalign(GTK_LABEL(ui.status),0);
    gtk_label_set_max_width_chars(GTK_LABEL(ui.status),56);
    ui.spinner=gtk_spinner_new();
    pack(footer,ui.spinner,false);
    pack(footer,ui.status,true);
    ui.cancel=gtk_button_new_with_label("Stop");
    gtk_button_set_relief(GTK_BUTTON(ui.cancel),GTK_RELIEF_NONE);
    gtk_widget_set_tooltip_text(ui.cancel,"Cancel (Esc)");
    g_signal_connect(ui.cancel,"clicked",G_CALLBACK(stop),NULL);
    pack(footer,ui.cancel,false);
    pack(frame,footer,false);
    return frame;
}

static void style(void) {
    const char *css =
        ".headline { font-size: 23pt; font-weight: 700; }"
        ".subtitle { font-size: 11pt; opacity: 0.72; }"
        ".small { font-size: 9.5pt; opacity: 0.77; }"
        ".primary { background-image: none; background-color: #087c70; color: white;"
        " border-radius: 12px; border: 0; padding: 11px 20px; font-size: 11pt; font-weight: bold;"
        " text-shadow: none; box-shadow: none; }"
        ".primary:hover { background-color: #056155; }"
        ".primary:disabled { opacity: 0.5; }"
        ".input, .idea { background-image: none; background-color: @theme_base_color;"
        " border: 1px solid alpha(@theme_fg_color, 0.16); border-radius: 12px;"
        " box-shadow: 0 1px 2px alpha(black,0.04); }"
        ".input { padding: 3px 6px; }"
        ".input entry { background: transparent; font-size: 11pt; border: none; box-shadow:none; }"
        ".idea { padding: 13px 15px; font-size: 10.5pt; }"
        ".idea:hover { background-color: alpha(#18aa96,0.10); border-color: #0c9d88; }"
        ".idea image, .assistant { color: #0b9383; }"
        ".message { font-size: 12pt; }"
        ".author, .assistant, .subheading { font-size: 11pt; font-weight: bold; }"
        ".author { opacity: 0.72; }"
        ".chat viewport { background-color: @theme_bg_color; }";
    g_autoptr(GtkCssProvider) provider = gtk_css_provider_new();
    g_autoptr(GError) e = NULL;
    if (!gtk_css_provider_load_from_data(provider,css,-1,&e)) g_printerr("%s\n",e->message);
    gtk_style_context_add_provider_for_screen(gdk_screen_get_default(), GTK_STYLE_PROVIDER(provider),
                                              GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
}

int ui_run(void) {
    g_set_application_name("Nino");
    g_set_prgname("nino-assistant");
    if (!gtk_init_check(NULL,NULL)) {
        g_printerr("Open Nino in a Linux desktop session or use --help.\n"); return 1;
    }
    ui.settings = settings_load();
    ui.installed = models_present();
    files_init(&ui.files);
    style();
    ui.win=gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(ui.win),"Nino");
    gtk_window_set_default_size(GTK_WINDOW(ui.win),596,636);
    gtk_window_set_icon_name(GTK_WINDOW(ui.win),"nino-assistant");
    g_signal_connect(ui.win,"delete-event",G_CALLBACK(closing),NULL);
    g_signal_connect(ui.win,"key-press-event",G_CALLBACK(key_press),NULL);
    GtkWidget *header=gtk_header_bar_new();
    gtk_header_bar_set_show_close_button(GTK_HEADER_BAR(header),TRUE);
    gtk_header_bar_set_title(GTK_HEADER_BAR(header),"Nino");
    ui.clear=icon_button("document-new-symbolic","New conversation",G_CALLBACK(clear_chat));
    ui.prefs=icon_button("preferences-system-symbolic","Preferences",G_CALLBACK(settings));
    ui.voice=icon_button("audio-volume-high-symbolic","Spoken replies",G_CALLBACK(toggle_voice));
    ui.voice_image=gtk_button_get_image(GTK_BUTTON(ui.voice));
    voice_icon();
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header),ui.clear);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header),ui.prefs);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header),ui.voice);
    gtk_window_set_titlebar(GTK_WINDOW(ui.win),header);
    GtkWidget *body=box(GTK_ORIENTATION_VERTICAL,0);
    gtk_container_add(GTK_CONTAINER(ui.win),body);
    ui.stack=gtk_stack_new();
    ui.intro=welcome();
    gtk_stack_add_named(GTK_STACK(ui.stack),ui.intro,"welcome");
    ui.chat=styled(gtk_scrolled_window_new(NULL,NULL),"chat");
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(ui.chat),GTK_POLICY_NEVER,GTK_POLICY_AUTOMATIC);
    ui.messages=box(GTK_ORIENTATION_VERTICAL,22);
    margins(ui.messages,28,24);
    gtk_container_add(GTK_CONTAINER(ui.chat),ui.messages);
    g_signal_connect(ui.messages,"size-allocate",G_CALLBACK(scroll_end),NULL);
    gtk_stack_add_named(GTK_STACK(ui.stack),ui.chat,"conversation");
    pack(body,ui.stack,true);
    pack(body,composer(),false);
    gtk_widget_show_all(ui.win);
    update_controls();
    status(ui.installed ? "Ready   ·   Ctrl+Space to talk" : "Text commands ready   ·   Download models for voice and chat");
    gtk_main();
    model_stop();
    speech_free();
    files_free(&ui.files);
    g_free(ui.text); g_free(ui.document);
    gtk_widget_destroy(ui.win);
    return 0;
}
