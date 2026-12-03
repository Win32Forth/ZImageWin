/* ZImager 1.9.2 decisions shared by ARM64 and x64.
   Catalog paths use forward slashes. A backslash is treated as a slash. */
#ifndef ZIMAGEWIN_LEVEL19_H
#define ZIMAGEWIN_LEVEL19_H

#include <stddef.h>

#define ZI19_VERSION L"1.9.2"
#define ZI19_MAX_SERVERS 8
#define ZI19_PATH 260

enum {
    ZI19_FRAME_NONE = 0,
    ZI19_FRAME_RED,
    ZI19_FRAME_PURPLE,
    ZI19_FRAME_GREEN
};

enum {
    ZI19_STEP_COPY = 0,
    ZI19_STEP_SKIP_TREE,
    ZI19_STEP_SKIP_FILES,
    ZI19_STEP_RESUME
};

enum {
    ZI19_FOLLOW_KEPT = 0,
    ZI19_FOLLOW_RESCAN,
    ZI19_FOLLOW_LEFT
};

typedef struct Zi19Server {
    wchar_t id[48];
    wchar_t name[96];
    wchar_t unc[ZI19_PATH];
    wchar_t host[64];
    wchar_t nas[ZI19_PATH];
    wchar_t duty[16];
    wchar_t follows[48];
} Zi19Server;

typedef struct Zi19Place {
    wchar_t main_id[48];
    wchar_t mirror_id[48];
    wchar_t folder[ZI19_PATH];
    wchar_t file[ZI19_PATH];
    int files_done;
    int subtree_done;
    int finished;
} Zi19Place;

/* 0 when the running helper already is this app's build. An empty report is older. */
int zi19_needs_update(const wchar_t *running);
/* 1 only when the port check saw a refusal. Unknown stays 0. */
int zi19_replace_allowed(int port_listening);

int zi19_valid_day(int year, int month, int day);
int zi19_parse_day(const wchar_t *text, int *year, int *month, int *day);
int zi19_matches_day(const wchar_t *name, const wchar_t *date);
/* 1 wrote a Photos/YYYY/... path. 0 means two folders share that day. -1 is not a day. */
int zi19_dated_folder(int year, int month, int day, const wchar_t *const *names, int count,
                      wchar_t *dest, size_t cap);
int zi19_already_placed(const wchar_t *path, int year, int month, int day);

int zi19_unique_name(const wchar_t *base, const wchar_t *const *taken, int count,
                     wchar_t *dest, size_t cap);
int zi19_clean_nas(const wchar_t *text, wchar_t *dest, size_t cap);
int zi19_suggested_nas(const wchar_t *library, const wchar_t *volume, wchar_t *dest, size_t cap);

int zi19_link(Zi19Server *rows, int count, const wchar_t *main_id, const wchar_t *mirror_id);
void zi19_unlink(Zi19Server *rows, int count);
void zi19_menu_title(const Zi19Server *row, int active, wchar_t *dest, size_t cap);

/* photo.jpg stays free. A taken name becomes photo-2.jpg, then photo-3.jpg. */
int zi19_beside_name(const wchar_t *file_name, const wchar_t *const *taken, int count,
                     wchar_t *dest, size_t cap);
int zi19_beside_path(const wchar_t *relative, const wchar_t *const *taken, int count,
                     wchar_t *dest, size_t cap);
int zi19_beside_sidecar(const wchar_t *photo_source, const wchar_t *photo_dest,
                        const wchar_t *sidecar, wchar_t *dest, size_t cap);

int zi19_frame(int orphan, int selected);
/* Rewrites role and keeps every other line. role "mirror" adds the line. Any other role removes it. */
int zi19_role_text(const char *text, const char *role, char *dest, size_t cap);

void zi19_place_empty(Zi19Place *place, const wchar_t *main_id, const wchar_t *mirror_id);
int zi19_should_continue(const Zi19Place *place, const wchar_t *main_id, const wchar_t *mirror_id);
int zi19_step(const wchar_t *folder, const Zi19Place *place);
int zi19_skip_file(const wchar_t *name, const Zi19Place *place, const wchar_t *folder);

/* 1 when this mirror path is absent from main and was not recovered there. */
int zi19_orphan_path(const wchar_t *relative, int on_main, const wchar_t *recovered_main);

int zi19_follow(int updated, int timed_out, int unsupported, int offline, int refused);

/* Returns the number of failed checks. */
int zi19_self_check(void);

#endif
