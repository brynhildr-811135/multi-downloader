#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL3/SDL.h>
#include <SDL3/SDL_main.h>

#define NK_INCLUDE_FIXED_TYPES
#define NK_INCLUDE_STANDARD_BOOL
#define NK_INCLUDE_STANDARD_IO
#define NK_INCLUDE_STANDARD_VARARGS
#define NK_INCLUDE_DEFAULT_ALLOCATOR
#define NK_INCLUDE_FONT_BAKING
#define NK_INCLUDE_DEFAULT_FONT
#define NK_INCLUDE_COMMAND_USERDATA
#define NK_INCLUDE_VERTEX_BUFFER_OUTPUT
#define NK_IMPLEMENTATION
#include "nuklear.h"
#define NK_SDL3_RENDERER_IMPLEMENTATION
#include "nuklear_sdl3_renderer.h"

#include "../headers/engine.h"

#define PATH_LEN 4096
#define MAX_DOWNLOADS 16
#define RESTART_DELAY_MS 200

typedef struct {
    char url[MAX_URL];
    char output[PATH_LEN];
    char sha[128];
    int threads;
    nk_bool insecure;
    download_t *dl;
    dl_status_t st;
    char notice[256];
    int restart_pending;
    Uint64 restart_at;
    int deleting;
} item_t;

typedef struct {
    item_t items[MAX_DOWNLOADS];
    char url[MAX_URL];
    char output[PATH_LEN];
    char sha[128];
    int threads;
    nk_bool insecure;
    char notice[256];
    SDL_Mutex *dialog_lock;
    char dialog_path[PATH_LEN];
    char dialog_error[256];
} app_t;

static void SDLCALL on_dialog(void *userdata, const char *const *files, int filter) {
    app_t *a = userdata;
    (void)filter;
    SDL_LockMutex(a->dialog_lock);
    if (!files)
        snprintf(a->dialog_error, sizeof(a->dialog_error),
                 "No file dialog available, type the path. (%s)", SDL_GetError());
        else if (files[0])
            snprintf(a->dialog_path, sizeof(a->dialog_path), "%s", files[0]);
    SDL_UnlockMutex(a->dialog_lock);
}

static void take_dialog_result(app_t *a) {
    SDL_LockMutex(a->dialog_lock);
    if (a->dialog_path[0]) {
        snprintf(a->output, sizeof(a->output), "%s", a->dialog_path);
        a->dialog_path[0] = '\0';
    }
    if (a->dialog_error[0]) {
        snprintf(a->notice, sizeof(a->notice), "%s", a->dialog_error);
        a->dialog_error[0] = '\0';
    }
    SDL_UnlockMutex(a->dialog_lock);
}

static void default_output(const char *url, char *out, size_t outlen) {
    const char *p = strstr(url, "://");
    p = p ? p + 3 : url;
    size_t end = strcspn(p, "?#"), start = end;
    while (start > 0 && p[start - 1] != '/') start--;
    int has_path = start > 0;
    int len = (int)(end - start);
    if (!has_path || len == 0 || !strncmp(p + start, "..", len))
        snprintf(out, outlen, "download.bin");
    else
        snprintf(out, outlen, "%.*s", len, p + start);
}

static int item_present(const item_t *it) { return it->url[0] != '\0'; }
static int item_running(const item_t *it) { return it->dl && !dl_finished(&it->st); }

static item_t *alloc_slot(app_t *a) {
    for (int i = 0; i < MAX_DOWNLOADS; i++)
        if (!item_present(&a->items[i])) return &a->items[i];
        return NULL;
}

static void do_start(item_t *it) {
    it->notice[0] = '\0';
    dl_options_t opt = {
        .url = it->url, .output = it->output, .sha256 = it->sha,
        .threads = it->threads, .insecure = it->insecure,
    };
    dl_status_t old = it->st;
    it->dl = dl_start(&opt);
    memset(&it->st, 0, sizeof(it->st));
    if (it->dl) {
        it->st.have = old.have;
        it->st.total = old.total;
        it->st.parts = old.parts;
    } else {
        snprintf(it->notice, sizeof(it->notice), "Could not start the download.");
    }
}

static void request_restart(item_t *it) {
    if (it->deleting) return;
    it->notice[0] = '\0';
    if (it->dl) { dl_free(it->dl); it->dl = NULL; }
    it->restart_pending = 1;
    it->restart_at = SDL_GetTicks() + RESTART_DELAY_MS;
}

static void delete_files(const char *output) {
    if (!output || !output[0]) return;
    remove(output);
    char tmp[PATH_LEN + 32];
    static const char *sufs[] = {".part", ".part.meta", ".meta"};
    for (size_t i = 0; i < sizeof(sufs) / sizeof(sufs[0]); i++) {
        snprintf(tmp, sizeof(tmp), "%s%s", output, sufs[i]);
        remove(tmp);
    }
}

static int request_delete(item_t *it) {
    if (it->deleting) return 0;
    it->deleting = 1;
    it->restart_pending = 0;
    if (it->dl) { dl_cancel(it->dl); return 0; }
    delete_files(it->output);
    memset(it, 0, sizeof(*it));
    return 1;
}

static void escape_field(const char *in, char *out, size_t n) {
    size_t o = 0;
    for (; *in && o + 2 < n; in++) {
        char c = *in;
        if (c == '\\') { out[o++] = '\\'; out[o++] = '\\'; }
        else if (c == '\t') { out[o++] = '\\'; out[o++] = 't'; }
        else if (c == '\n') { out[o++] = '\\'; out[o++] = 'n'; }
        else if (c == '\r') { out[o++] = '\\'; out[o++] = 'r'; }
        else out[o++] = c;
    }
    out[o] = '\0';
}

static void unescape_field(const char *in, char *out, size_t n) {
    size_t o = 0;
    for (; *in && o + 1 < n; in++) {
        if (*in == '\\' && in[1]) {
            in++;
            if (*in == 't') out[o++] = '\t';
            else if (*in == 'n') out[o++] = '\n';
            else if (*in == 'r') out[o++] = '\r';
            else out[o++] = *in;
        } else out[o++] = *in;
    }
    out[o] = '\0';
}

static void session_path(char *out, size_t n) {
    char *pref = SDL_GetPrefPath("", "multi-downloader");
    if (!pref) { out[0] = '\0'; return; }
    snprintf(out, n, "%ssession.txt", pref);
    SDL_free(pref);
}

static void save_session(app_t *a) {
    char path[PATH_LEN];
    session_path(path, sizeof(path));
    if (!path[0]) return;
    FILE *f = fopen(path, "wb");
    if (!f) return;

    char eu[MAX_URL * 2 + 2], eo[PATH_LEN * 2 + 2], es[512];
    for (int i = 0; i < MAX_DOWNLOADS; i++) {
        item_t *it = &a->items[i];
        if (!item_present(it) || it->deleting) continue;
        int done = (it->st.state == DL_DONE) ? 1 : 0;
        escape_field(it->url, eu, sizeof(eu));
        escape_field(it->output, eo, sizeof(eo));
        escape_field(it->sha, es, sizeof(es));
        fprintf(f, "%s\t%s\t%s\t%d\t%d\t%d\n",
                eu, eo, es, it->threads, (int)it->insecure, done);
    }
    fclose(f);
}

static void load_session(app_t *a) {
    char path[PATH_LEN];
    session_path(path, sizeof(path));
    if (!path[0]) return;
    FILE *f = fopen(path, "rb");
    if (!f) return;

    static char line[32768];
    while (fgets(line, sizeof(line), f)) {
        size_t L = strlen(line);
        while (L > 0 && (line[L - 1] == '\n' || line[L - 1] == '\r'))
            line[--L] = '\0';
        if (!L) continue;

        char *fields[6] = {0};
        int nf = 0;
        char *p = line;
        fields[nf++] = p;
        while (*p && nf < 6) {
            if (*p == '\t') { *p = '\0'; fields[nf++] = p + 1; }
            p++;
        }
        if (nf < 6) continue;

        char url[MAX_URL], out[PATH_LEN], sha[128];
        unescape_field(fields[0], url, sizeof(url));
        unescape_field(fields[1], out, sizeof(out));
        unescape_field(fields[2], sha, sizeof(sha));
        int threads = atoi(fields[3]);
        int insecure = atoi(fields[4]);
        int done = atoi(fields[5]);

        item_t *it = alloc_slot(a);
        if (!it) break;
        memset(it, 0, sizeof(*it));
        snprintf(it->url, sizeof(it->url), "%s", url);
        snprintf(it->output, sizeof(it->output), "%s", out);
        snprintf(it->sha, sizeof(it->sha), "%s", sha);
        it->threads = threads;
        it->insecure = insecure;

        if (done) {
            it->st.state = DL_DONE;
            it->st.total = 1;
            it->st.have = 1;
        } else {
            do_start(it);
        }
    }
    fclose(f);
}

static void add_download(app_t *a) {
    a->notice[0] = '\0';
    if (!a->url[0]) {
        snprintf(a->notice, sizeof(a->notice), "Paste a URL first.");
        return;
    }
    if (!a->output[0]) default_output(a->url, a->output, sizeof(a->output));

    item_t *it = alloc_slot(a);
    if (!it) {
        snprintf(a->notice, sizeof(a->notice),
                 "Too many downloads (%d). Remove one first.", MAX_DOWNLOADS);
        return;
    }

    memset(it, 0, sizeof(*it));
    snprintf(it->url, sizeof(it->url), "%s", a->url);
    snprintf(it->output, sizeof(it->output), "%s", a->output);
    snprintf(it->sha, sizeof(it->sha), "%s", a->sha);
    it->threads = a->threads;
    it->insecure = a->insecure;

    do_start(it);
    if (!it->dl) {
        snprintf(a->notice, sizeof(a->notice), "Could not start the download.");
        memset(it, 0, sizeof(*it));
        return;
    }

    a->url[0] = '\0';
    a->output[0] = '\0';
    a->sha[0] = '\0';
    save_session(a);
}

static void remove_item(item_t *it) {
    if (it->dl) {
        dl_cancel(it->dl);
        dl_free(it->dl);
    }
    memset(it, 0, sizeof(*it));
}

static void type_text(struct nk_context *ctx, const char *text) {
    int left = (int)strlen(text);
    while (left > 0) {
        nk_rune rune;
        int n = nk_utf_decode(text, &rune, left);
        if (n <= 0) break;
        nk_input_unicode(ctx, rune);
        text += n;
        left -= n;
    }
}

static void field(struct nk_context *ctx, char *buf, int max, int locked) {
    nk_flags flags = locked ? (NK_EDIT_READ_ONLY | NK_EDIT_SELECTABLE) : NK_EDIT_FIELD;
    nk_edit_string_zero_terminated(ctx, flags, buf, max, nk_filter_default);
}

static void draw_item(app_t *a, item_t *it, struct nk_context *ctx) {
    int busy = item_running(it);
    const dl_status_t *s = &it->st;
    int done = (s->state == DL_DONE);
    char line[256];

    nk_layout_row_dynamic(ctx, 18, 1);
    nk_label(ctx, it->output, NK_TEXT_LEFT);

    if (it->deleting) {
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label(ctx, "Deleting...", NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 12, 1);
        nk_label(ctx, "", NK_TEXT_LEFT);
        return;
    }

    if (it->dl) {
        static const char *names[] = {
            "Connecting...", "Downloading", "Verifying SHA-256...",
            "Complete", "Stopped", "Error"
        };
        int st_idx = (int)s->state;
        if (st_idx < 0 || st_idx > 5) st_idx = 0;
        double pct = s->total > 0 ? s->have * 100.0 / s->total : 0;
        nk_layout_row_dynamic(ctx, 18, 1);
        snprintf(line, sizeof(line), "%s  %.1f%%  (%.1f of %.1f MB)",
                 names[st_idx], pct, s->have / 1048576.0, s->total / 1048576.0);
        nk_label(ctx, line, NK_TEXT_LEFT);

        nk_layout_row_dynamic(ctx, 18, 1);
        nk_size value = (nk_size)(pct * 10);
        nk_progress(ctx, &value, 1000, nk_false);

        if (s->state == DL_DOWNLOADING) {
            long eta = s->speed > 0 ? (long)((s->total - s->have) / s->speed) : 0;
            nk_layout_row_dynamic(ctx, 18, 1);
            snprintf(line, sizeof(line),
                     "%.2f MB/s   ETA %02ld:%02ld:%02ld   %d parts",
                     s->speed / 1048576.0, eta / 3600, (eta % 3600) / 60, eta % 60,
                     s->parts);
            nk_label(ctx, line, NK_TEXT_LEFT);
        }
    } else if (done) {
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label(ctx, "Complete (100%)", NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_size v = 1000;
        nk_progress(ctx, &v, 1000, nk_false);
    } else {
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label(ctx, "(not started)", NK_TEXT_LEFT);
    }

    if (s->message[0]) {
        nk_layout_row_dynamic(ctx, 30, 1);
        nk_label_wrap(ctx, s->message);
    }
    if (it->notice[0]) {
        nk_layout_row_dynamic(ctx, 30, 1);
        nk_label_wrap(ctx, it->notice);
    }

    if (it->restart_pending) {
        nk_layout_row_dynamic(ctx, 28, 1);
        nk_label(ctx, "Resuming...", NK_TEXT_LEFT);
    } else if (busy) {
        nk_layout_row_dynamic(ctx, 28, 3);
        if (nk_button_label(ctx, "Pause")) dl_cancel(it->dl);
        if (nk_button_label(ctx, "Remove")) { remove_item(it); save_session(a); return; }
        if (nk_button_label(ctx, "Delete")) {
            if (request_delete(it)) save_session(a);
            return;
        }
    } else if (done) {
        nk_layout_row_dynamic(ctx, 28, 2);
        if (nk_button_label(ctx, "Remove")) { remove_item(it); save_session(a); return; }
        if (nk_button_label(ctx, "Delete")) {
            if (request_delete(it)) save_session(a);
            return;
        }
    } else if (it->dl && s->resumable) {
        nk_layout_row_dynamic(ctx, 28, 3);
        if (nk_button_label(ctx, "Resume")) request_restart(it);
        if (nk_button_label(ctx, "Remove")) { remove_item(it); save_session(a); return; }
        if (nk_button_label(ctx, "Delete")) {
            if (request_delete(it)) save_session(a);
            return;
        }
    } else if (it->dl) {
        nk_layout_row_dynamic(ctx, 28, 3);
        if (nk_button_label(ctx, "Retry")) request_restart(it);
        if (nk_button_label(ctx, "Remove")) { remove_item(it); save_session(a); return; }
        if (nk_button_label(ctx, "Delete")) {
            if (request_delete(it)) save_session(a);
            return;
        }
    } else {
        nk_layout_row_dynamic(ctx, 28, 3);
        if (nk_button_label(ctx, "Start")) do_start(it);
        if (nk_button_label(ctx, "Remove")) { remove_item(it); save_session(a); return; }
        if (nk_button_label(ctx, "Delete")) {
            if (request_delete(it)) save_session(a);
            return;
        }
    }

    nk_layout_row_dynamic(ctx, 12, 1);
    nk_label(ctx, "", NK_TEXT_LEFT);
}

static void draw(app_t *a, struct nk_context *ctx, SDL_Window *win, int w, int h) {
    if (nk_begin(ctx, "main", nk_rect(0, 0, (float)w, (float)h), 0)) {
        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label(ctx, "New download - URL", NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 28, 1);
        field(ctx, a->url, sizeof(a->url), 0);

        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label(ctx, "Save to", NK_TEXT_LEFT);
        nk_layout_row_template_begin(ctx, 28);
        nk_layout_row_template_push_dynamic(ctx);
        nk_layout_row_template_push_static(ctx, 100);
        nk_layout_row_template_end(ctx);
        field(ctx, a->output, sizeof(a->output), 0);
        if (nk_button_label(ctx, "Browse..."))
            SDL_ShowSaveFileDialog(on_dialog, a, win, NULL, 0,
                                   a->output[0] ? a->output : NULL);

            nk_layout_row_dynamic(ctx, 18, 1);
        nk_label(ctx, "SHA-256 (optional)", NK_TEXT_LEFT);
        nk_layout_row_dynamic(ctx, 28, 1);
        field(ctx, a->sha, sizeof(a->sha), 0);

        nk_layout_row_dynamic(ctx, 26, 2);
        nk_property_int(ctx, "Threads (0=auto)", 0, &a->threads,
                        MAX_MANUAL_THREADS, 1, 0.2f);
        nk_checkbox_label(ctx, "Skip TLS verification (unsafe)", &a->insecure);

        nk_layout_row_dynamic(ctx, 32, 1);
        if (nk_button_label(ctx, "Add download")) add_download(a);

        if (a->notice[0]) {
            nk_layout_row_dynamic(ctx, 20, 1);
            nk_label_wrap(ctx, a->notice);
        }

        nk_layout_row_dynamic(ctx, 18, 1);
        nk_label(ctx, "Downloads", NK_TEXT_LEFT);

        int any = 0;
        for (int i = 0; i < MAX_DOWNLOADS; i++) {
            if (!item_present(&a->items[i])) continue;
            any = 1;
            draw_item(a, &a->items[i], ctx);
        }
        if (!any) {
            nk_layout_row_dynamic(ctx, 18, 1);
            nk_label(ctx, "(no downloads yet)", NK_TEXT_LEFT);
        }
    }
    nk_end(ctx);
}

int main(int argc, char **argv) {
    static app_t app;
    if (argc > 1) snprintf(app.url, sizeof(app.url), "%s", argv[1]);
    if (argc > 2) snprintf(app.output, sizeof(app.output), "%s", argv[2]);

    SDL_Window *win;
    SDL_Renderer *renderer;
    if (dl_global_init() != 0 || !SDL_Init(SDL_INIT_VIDEO) ||
        !SDL_CreateWindowAndRenderer("multi-downloader", 720, 560,
                                     SDL_WINDOW_RESIZABLE, &win, &renderer)) {
        fprintf(stderr, "Could not open the window: %s\n", SDL_GetError());
    return 1;
                                     }
                                     SDL_SetRenderVSync(renderer, 1);
                                     app.dialog_lock = SDL_CreateMutex();

                                     float scale = SDL_GetWindowDisplayScale(win);
                                     if (scale <= 0) scale = 1;
                                     SDL_SetRenderScale(renderer, scale, scale);
    SDL_SetWindowMinimumSize(win, (int)(520 * scale), (int)(420 * scale));
    SDL_SetWindowSize(win, (int)(720 * scale), (int)(560 * scale));

    struct nk_context *ctx = nk_sdl_init(win, renderer, nk_sdl_allocator());
    struct nk_font_atlas *atlas = nk_sdl_font_stash_begin(ctx);
    struct nk_font *font = nk_font_atlas_add_default(atlas, 13 * scale, NULL);
    nk_sdl_font_stash_end(ctx);
    font->handle.height /= scale;
    nk_style_set_font(ctx, &font->handle);
    SDL_StartTextInput(win);

    load_session(&app);

    int quit = 0;
    while (!quit) {
        int busy = 0;
        for (int i = 0; i < MAX_DOWNLOADS; i++) {
            item_t *it = &app.items[i];
            if (it->dl && !dl_finished(&it->st)) { busy = 1; break; }
            if (it->restart_pending || it->deleting) { busy = 1; break; }
        }

        SDL_Event e;
        nk_input_begin(ctx);
        if (SDL_WaitEventTimeout(&e, busy ? 100 : 500)) {
            do {
                if (e.type == SDL_EVENT_QUIT) quit = 1;
                SDL_ConvertEventToRenderCoordinates(renderer, &e);
                if (e.type == SDL_EVENT_TEXT_INPUT) type_text(ctx, e.text.text);
                else nk_sdl_handle_event(ctx, &e);
            } while (SDL_PollEvent(&e));
        }
        nk_input_end(ctx);

        take_dialog_result(&app);

        for (int i = 0; i < MAX_DOWNLOADS; i++) {
            item_t *it = &app.items[i];
            if (it->dl) dl_poll(it->dl, &it->st);
        }

        Uint64 now = SDL_GetTicks();
        for (int i = 0; i < MAX_DOWNLOADS; i++) {
            item_t *it = &app.items[i];
            if (it->restart_pending && !it->deleting && now >= it->restart_at) {
                it->restart_pending = 0;
                do_start(it);
            }
        }

        int session_changed = 0;
        for (int i = 0; i < MAX_DOWNLOADS; i++) {
            item_t *it = &app.items[i];
            if (!it->deleting) continue;
            if (it->dl) {
                if (!dl_finished(&it->st)) continue;
                dl_free(it->dl);
                it->dl = NULL;
            }
            delete_files(it->output);
            memset(it, 0, sizeof(*it));
            session_changed = 1;
        }
        if (session_changed) save_session(&app);

        int w, h;
        SDL_GetWindowSizeInPixels(win, &w, &h);
        draw(&app, ctx, win, (int)(w / scale), (int)(h / scale));

        SDL_SetRenderDrawColor(renderer, 30, 30, 30, 255);
        SDL_RenderClear(renderer);
        nk_sdl_render(ctx, NK_ANTI_ALIASING_ON);
        SDL_RenderPresent(renderer);
    }

    save_session(&app);
    SDL_HideWindow(win);

    for (int i = 0; i < MAX_DOWNLOADS; i++)
        if (app.items[i].dl) dl_cancel(app.items[i].dl);

        for (int i = 0; i < MAX_DOWNLOADS; i++) {
            item_t *it = &app.items[i];
            if (it->dl) { dl_free(it->dl); it->dl = NULL; }
            if (it->deleting) delete_files(it->output);
        }

        nk_sdl_shutdown(ctx);
    SDL_DestroyRenderer(renderer);
    SDL_DestroyWindow(win);
    SDL_DestroyMutex(app.dialog_lock);
    SDL_Quit();
    dl_global_cleanup();
    return 0;
}
