#include "level19.h"

#include <stdio.h>
#include <string.h>
#include <wchar.h>

static int zi19_leap(int year) {
    return (year % 4 == 0 && year % 100 != 0) || (year % 400 == 0);
}

static void zi19_slash(wchar_t *text) {
    wchar_t *p;

    for (p = text; *p; p++) {
        if (*p == L'\\') {
            *p = L'/';
        }
    }
}

static const wchar_t *zi19_leaf(const wchar_t *path) {
    const wchar_t *slash = path;

    while (*path) {
        if (*path == L'/' || *path == L'\\') {
            slash = path + 1;
        }
        path++;
    }
    return slash;
}

static void zi19_copy(wchar_t *dest, size_t cap, const wchar_t *src) {
    size_t i = 0;

    if (!dest || cap == 0) {
        return;
    }
    if (!src) {
        dest[0] = L'\0';
        return;
    }
    while (src[i] && i + 1 < cap) {
        dest[i] = src[i];
        i++;
    }
    dest[i] = L'\0';
}

static int zi19_eq(const wchar_t *a, const wchar_t *b) {
    if (!a || !b) {
        return 0;
    }
    return wcscmp(a, b) == 0;
}

static int zi19_blank(const wchar_t *text) {
    if (!text) {
        return 1;
    }
    while (*text == L' ' || *text == L'\t' || *text == L'\r' || *text == L'\n') {
        text++;
    }
    return *text == L'\0';
}

int zi19_needs_update(const wchar_t *running) {
    if (!running || !running[0]) {
        return 1;
    }
    return wcscmp(running, ZI19_VERSION) != 0;
}

int zi19_replace_allowed(int port_listening) {
    return port_listening == 0;
}

int zi19_valid_day(int year, int month, int day) {
    static const int days[] = {0, 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int max;

    if (year < 1800 || year > 2100 || month < 1 || month > 12) {
        return 0;
    }
    max = days[month];
    if (month == 2 && zi19_leap(year)) {
        max = 29;
    }
    return day >= 1 && day <= max;
}

int zi19_parse_day(const wchar_t *text, int *year, int *month, int *day) {
    wchar_t head[16];
    int i;
    wchar_t sep;

    if (year) {
        *year = 0;
    }
    if (month) {
        *month = 0;
    }
    if (day) {
        *day = 0;
    }
    if (!text) {
        return 0;
    }
    while (*text == L' ' || *text == L'\t') {
        text++;
    }
    for (i = 0; i < 10 && text[i]; i++) {
        head[i] = text[i];
    }
    if (i < 10) {
        return 0;
    }
    head[10] = L'\0';
    if (head[4] == L'-' && head[7] == L'-') {
        sep = L'-';
    } else if (head[4] == L':' && head[7] == L':') {
        sep = L':';
    } else {
        return 0;
    }
    for (i = 0; i < 10; i++) {
        if (i == 4 || i == 7) {
            if (head[i] != sep) {
                return 0;
            }
        } else if (head[i] < L'0' || head[i] > L'9') {
            return 0;
        }
    }
    {
        int y = (head[0] - L'0') * 1000 + (head[1] - L'0') * 100 + (head[2] - L'0') * 10 + (head[3] - L'0');
        int m = (head[5] - L'0') * 10 + (head[6] - L'0');
        int d = (head[8] - L'0') * 10 + (head[9] - L'0');

        if (!zi19_valid_day(y, m, d)) {
            return 0;
        }
        if (year) {
            *year = y;
        }
        if (month) {
            *month = m;
        }
        if (day) {
            *day = d;
        }
    }
    return 1;
}

int zi19_matches_day(const wchar_t *name, const wchar_t *date) {
    size_t n;

    if (!name || !date || !date[0]) {
        return 0;
    }
    if (zi19_eq(name, date)) {
        return 1;
    }
    n = wcslen(date);
    if (wcsncmp(name, date, n) != 0 || name[n] != L' ') {
        return 0;
    }
    return !zi19_blank(name + n + 1);
}

int zi19_dated_folder(int year, int month, int day, const wchar_t *const *names, int count,
                      wchar_t *dest, size_t cap) {
    wchar_t date[16];
    const wchar_t *match = NULL;
    int matches = 0;
    int i;

    if (dest && cap) {
        dest[0] = L'\0';
    }
    if (!zi19_valid_day(year, month, day) || !dest || cap < 32) {
        return -1;
    }
    swprintf_s(date, 16, L"%04d-%02d-%02d", year, month, day);
    for (i = 0; i < count; i++) {
        if (names && names[i] && zi19_matches_day(names[i], date)) {
            matches++;
            match = names[i];
        }
    }
    if (matches > 1) {
        return 0;
    }
    if (matches == 1 && match) {
        swprintf_s(dest, cap, L"Photos/%04d/%s", year, match);
        return 1;
    }
    swprintf_s(dest, cap, L"Photos/%04d/%s", year, date);
    return 1;
}

int zi19_already_placed(const wchar_t *path, int year, int month, int day) {
    wchar_t copy[ZI19_PATH];
    wchar_t prefix[32];
    wchar_t date[16];
    wchar_t *rest;
    wchar_t *slash;
    wchar_t saved;

    if (!path || !zi19_valid_day(year, month, day)) {
        return 0;
    }
    zi19_copy(copy, ZI19_PATH, path);
    zi19_slash(copy);
    swprintf_s(prefix, 32, L"Photos/%04d/", year);
    rest = wcsstr(copy, prefix);
    if (!rest) {
        return 0;
    }
    rest += wcslen(prefix);
    slash = wcschr(rest, L'/');
    if (!slash || slash[1] == L'\0') {
        return 0;
    }
    saved = *slash;
    *slash = L'\0';
    swprintf_s(date, 16, L"%04d-%02d-%02d", year, month, day);
    if (!zi19_matches_day(rest, date)) {
        *slash = saved;
        return 0;
    }
    *slash = saved;
    return 1;
}

int zi19_unique_name(const wchar_t *base, const wchar_t *const *taken, int count,
                     wchar_t *dest, size_t cap) {
    const wchar_t *root = (base && base[0]) ? base : L"Server";
    int n;
    int i;

    if (!dest || cap < 8) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (taken && taken[i] && zi19_eq(taken[i], root)) {
            break;
        }
    }
    if (i == count) {
        zi19_copy(dest, cap, root);
        return 1;
    }
    for (n = 2; n < 1000; n++) {
        swprintf_s(dest, cap, L"%s %d", root, n);
        for (i = 0; i < count; i++) {
            if (taken && taken[i] && zi19_eq(taken[i], dest)) {
                break;
            }
        }
        if (i == count) {
            return 1;
        }
    }
    return 0;
}

int zi19_clean_nas(const wchar_t *text, wchar_t *dest, size_t cap) {
    wchar_t buf[ZI19_PATH];
    wchar_t *p;
    int parts = 0;
    int prev_slash = 0;

    if (!dest || cap < 2) {
        return 0;
    }
    dest[0] = L'\0';
    if (!text) {
        return 0;
    }
    while (*text == L' ' || *text == L'\t') {
        text++;
    }
    zi19_copy(buf, ZI19_PATH, text);
    for (p = buf + wcslen(buf); p > buf && (p[-1] == L' ' || p[-1] == L'\t' || p[-1] == L'\r' || p[-1] == L'\n'); p--) {
        p[-1] = L'\0';
    }
    if (buf[0] != L'/' || buf[1] == L'/' || wcscmp(buf, L"/") == 0 || buf[wcslen(buf) - 1] == L'/') {
        return 0;
    }
    for (p = buf + 1; *p; p++) {
        if (*p == L'/') {
            if (prev_slash) {
                return 0;
            }
            prev_slash = 1;
            continue;
        }
        if (prev_slash || parts == 0) {
            if ((p[0] == L'.' && (p[1] == L'/' || p[1] == L'\0')) ||
                (p[0] == L'.' && p[1] == L'.' && (p[2] == L'/' || p[2] == L'\0'))) {
                return 0;
            }
            parts++;
            prev_slash = 0;
        }
    }
    if (parts < 1) {
        return 0;
    }
    zi19_copy(dest, cap, buf);
    return 1;
}

int zi19_suggested_nas(const wchar_t *library, const wchar_t *volume, wchar_t *dest, size_t cap) {
    wchar_t lib[ZI19_PATH];
    wchar_t vol[ZI19_PATH];
    const wchar_t *leaf;

    if (!dest || cap < 16 || !library) {
        return 0;
    }
    zi19_copy(lib, ZI19_PATH, library);
    zi19_slash(lib);
    while (wcslen(lib) > 1 && lib[wcslen(lib) - 1] == L'/') {
        lib[wcslen(lib) - 1] = L'\0';
    }
    vol[0] = L'\0';
    if (volume && volume[0]) {
        zi19_copy(vol, ZI19_PATH, volume);
        zi19_slash(vol);
        while (wcslen(vol) > 1 && vol[wcslen(vol) - 1] == L'/') {
            vol[wcslen(vol) - 1] = L'\0';
        }
    }
    leaf = zi19_leaf(lib);
    if (vol[0] && zi19_eq(lib, vol)) {
        swprintf_s(dest, cap, L"/volume1/%s", leaf);
        return 1;
    }
    if (vol[0] && wcsncmp(lib, vol, wcslen(vol)) == 0 && lib[wcslen(vol)] == L'/') {
        swprintf_s(dest, cap, L"/volume1/%s%s", zi19_leaf(vol), lib + wcslen(vol));
        return 1;
    }
    swprintf_s(dest, cap, L"/volume1/%s", leaf);
    return 1;
}

int zi19_link(Zi19Server *rows, int count, const wchar_t *main_id, const wchar_t *mirror_id) {
    int main_ok = 0;
    int mirror_ok = 0;
    int i;

    if (!rows || !main_id || !mirror_id || zi19_eq(main_id, mirror_id)) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (zi19_eq(rows[i].id, main_id)) {
            main_ok = 1;
        }
        if (zi19_eq(rows[i].id, mirror_id)) {
            mirror_ok = 1;
        }
    }
    if (!main_ok || !mirror_ok) {
        return 0;
    }
    for (i = 0; i < count; i++) {
        if (zi19_eq(rows[i].id, main_id)) {
            zi19_copy(rows[i].duty, 16, L"main");
            rows[i].follows[0] = L'\0';
        } else if (zi19_eq(rows[i].id, mirror_id)) {
            zi19_copy(rows[i].duty, 16, L"mirror");
            zi19_copy(rows[i].follows, 48, main_id);
        } else {
            rows[i].duty[0] = L'\0';
            rows[i].follows[0] = L'\0';
        }
    }
    return 1;
}

void zi19_unlink(Zi19Server *rows, int count) {
    int i;

    if (!rows) {
        return;
    }
    for (i = 0; i < count; i++) {
        rows[i].duty[0] = L'\0';
        rows[i].follows[0] = L'\0';
    }
}

void zi19_menu_title(const Zi19Server *row, int active, wchar_t *dest, size_t cap) {
    if (!dest || cap < 4 || !row) {
        return;
    }
    zi19_copy(dest, cap, row->name[0] ? row->name : L"Server");
    if (zi19_eq(row->duty, L"main") && wcslen(dest) + 8 < cap) {
        wcscat_s(dest, cap, L" \u00B7 Main");
    }
    if (zi19_eq(row->duty, L"mirror") && wcslen(dest) + 10 < cap) {
        wcscat_s(dest, cap, L" \u00B7 Mirror");
    }
    if (active && wcslen(dest) + 3 < cap) {
        wcscat_s(dest, cap, L" \u2713");
    }
}

static int zi19_taken(const wchar_t *name, const wchar_t *const *taken, int count) {
    int i;

    for (i = 0; i < count; i++) {
        if (taken && taken[i] && zi19_eq(taken[i], name)) {
            return 1;
        }
    }
    return 0;
}

int zi19_beside_name(const wchar_t *file_name, const wchar_t *const *taken, int count,
                     wchar_t *dest, size_t cap) {
    const wchar_t *dot;
    wchar_t stem[ZI19_PATH];
    wchar_t ext[64];
    int n;

    if (!file_name || !dest || cap < 8) {
        return 0;
    }
    dot = wcsrchr(file_name, L'.');
    if (!dot || dot == file_name) {
        zi19_copy(stem, ZI19_PATH, file_name);
        ext[0] = L'\0';
    } else {
        size_t nstem = (size_t)(dot - file_name);
        if (nstem >= ZI19_PATH) {
            nstem = ZI19_PATH - 1;
        }
        memcpy(stem, file_name, nstem * sizeof(wchar_t));
        stem[nstem] = L'\0';
        zi19_copy(ext, 64, dot);
    }
    if (!stem[0]) {
        return 0;
    }
    if (!zi19_taken(file_name, taken, count)) {
        zi19_copy(dest, cap, file_name);
        return 1;
    }
    for (n = 2; n <= 999; n++) {
        swprintf_s(dest, cap, L"%s-%d%s", stem, n, ext);
        if (!zi19_taken(dest, taken, count)) {
            return 1;
        }
    }
    return 0;
}

int zi19_beside_path(const wchar_t *relative, const wchar_t *const *taken, int count,
                     wchar_t *dest, size_t cap) {
    wchar_t folder[ZI19_PATH];
    wchar_t name[ZI19_PATH];
    const wchar_t *leaf_names[64];
    wchar_t leaf_store[64][ZI19_PATH];
    int leaf_count = 0;
    int i;
    const wchar_t *leaf = zi19_leaf(relative);
    size_t folder_len;

    if (!relative || !dest) {
        return 0;
    }
    folder_len = (size_t)(leaf - relative);
    if (folder_len > 0 && (relative[folder_len - 1] == L'/' || relative[folder_len - 1] == L'\\')) {
        folder_len--;
    }
    if (folder_len >= ZI19_PATH) {
        return 0;
    }
    memcpy(folder, relative, folder_len * sizeof(wchar_t));
    folder[folder_len] = L'\0';
    zi19_slash(folder);
    for (i = 0; i < count && leaf_count < 64; i++) {
        wchar_t parent[ZI19_PATH];
        const wchar_t *item_leaf;
        size_t parent_len;

        if (!taken || !taken[i]) {
            continue;
        }
        zi19_copy(parent, ZI19_PATH, taken[i]);
        zi19_slash(parent);
        item_leaf = zi19_leaf(parent);
        parent_len = (size_t)(item_leaf - parent);
        if (parent_len > 0 && parent[parent_len - 1] == L'/') {
            parent_len--;
        }
        parent[parent_len] = L'\0';
        if (!zi19_eq(parent, folder) && !((folder[0] == L'\0' || zi19_eq(folder, L".")) &&
                                          (parent[0] == L'\0' || zi19_eq(parent, L".")))) {
            continue;
        }
        zi19_copy(leaf_store[leaf_count], ZI19_PATH, item_leaf);
        leaf_names[leaf_count] = leaf_store[leaf_count];
        leaf_count++;
    }
    if (!zi19_beside_name(leaf, leaf_names, leaf_count, name, ZI19_PATH)) {
        return 0;
    }
    if (!folder[0] || zi19_eq(folder, L".")) {
        zi19_copy(dest, cap, name);
        return 1;
    }
    swprintf_s(dest, cap, L"%s/%s", folder, name);
    return 1;
}

int zi19_beside_sidecar(const wchar_t *photo_source, const wchar_t *photo_dest,
                        const wchar_t *sidecar, wchar_t *dest, size_t cap) {
    const wchar_t *photo_leaf = zi19_leaf(photo_source);
    const wchar_t *dest_leaf = zi19_leaf(photo_dest);
    const wchar_t *side_leaf = zi19_leaf(sidecar);
    wchar_t photo_stem[ZI19_PATH];
    wchar_t dest_stem[ZI19_PATH];
    wchar_t side_stem[ZI19_PATH];
    wchar_t folder[ZI19_PATH];
    const wchar_t *dot;
    size_t folder_len;

    if (!photo_source || !photo_dest || !sidecar || !dest) {
        return 0;
    }
    dot = wcsrchr(photo_leaf, L'.');
    zi19_copy(photo_stem, ZI19_PATH, photo_leaf);
    if (dot && dot != photo_leaf) {
        photo_stem[dot - photo_leaf] = L'\0';
    }
    dot = wcsrchr(dest_leaf, L'.');
    zi19_copy(dest_stem, ZI19_PATH, dest_leaf);
    if (dot && dot != dest_leaf) {
        dest_stem[dot - dest_leaf] = L'\0';
    }
    dot = wcsrchr(side_leaf, L'.');
    zi19_copy(side_stem, ZI19_PATH, side_leaf);
    if (dot && dot != side_leaf) {
        side_stem[dot - side_leaf] = L'\0';
    }
    if (!zi19_eq(side_stem, photo_stem)) {
        return 0;
    }
    folder_len = (size_t)(side_leaf - sidecar);
    if (folder_len > 0 && (sidecar[folder_len - 1] == L'/' || sidecar[folder_len - 1] == L'\\')) {
        folder_len--;
    }
    if (folder_len >= ZI19_PATH) {
        return 0;
    }
    memcpy(folder, sidecar, folder_len * sizeof(wchar_t));
    folder[folder_len] = L'\0';
    zi19_slash(folder);
    if (!folder[0] || zi19_eq(folder, L".")) {
        if (dot) {
            swprintf_s(dest, cap, L"%s%s", dest_stem, dot);
        } else {
            zi19_copy(dest, cap, dest_stem);
        }
        return 1;
    }
    if (dot) {
        swprintf_s(dest, cap, L"%s/%s%s", folder, dest_stem, dot);
    } else {
        swprintf_s(dest, cap, L"%s/%s", folder, dest_stem);
    }
    return 1;
}

int zi19_frame(int orphan, int selected) {
    if (orphan && selected) {
        return ZI19_FRAME_PURPLE;
    }
    if (orphan) {
        return ZI19_FRAME_RED;
    }
    if (selected) {
        return ZI19_FRAME_GREEN;
    }
    return ZI19_FRAME_NONE;
}

int zi19_role_text(const char *text, const char *role, char *dest, size_t cap) {
    const char *p = text ? text : "";
    size_t n = 0;

    if (!dest || cap < 2) {
        return 0;
    }
    while (*p) {
        const char *end = strchr(p, '\n');
        size_t len = end ? (size_t)(end - p) : strlen(p);
        const char *trim = p;
        int drop = 0;

        while (len > 0 && (*trim == ' ' || *trim == '\t')) {
            trim++;
            len--;
        }
        if (len >= 5 && strncmp(trim, "role:", 5) == 0) {
            drop = 1;
        }
        if (!drop) {
            if (n + (size_t)(end ? end - p + 1 : strlen(p)) + 1 >= cap) {
                dest[0] = '\0';
                return 0;
            }
            memcpy(dest + n, p, end ? (size_t)(end - p) : strlen(p));
            n += end ? (size_t)(end - p) : strlen(p);
            if (end) {
                dest[n++] = '\n';
            }
        }
        if (!end) {
            break;
        }
        p = end + 1;
    }
    while (n > 0 && (dest[n - 1] == '\n' || dest[n - 1] == '\r')) {
        n--;
    }
    if (role && strcmp(role, "mirror") == 0) {
        const char *line = "\nrole: \"mirror\"";
        if (n + strlen(line) + 2 >= cap) {
            dest[0] = '\0';
            return 0;
        }
        memcpy(dest + n, line, strlen(line));
        n += strlen(line);
    }
    if (n + 2 >= cap) {
        dest[0] = '\0';
        return 0;
    }
    dest[n++] = '\n';
    dest[n] = '\0';
    return 1;
}

void zi19_place_empty(Zi19Place *place, const wchar_t *main_id, const wchar_t *mirror_id) {
    if (!place) {
        return;
    }
    memset(place, 0, sizeof *place);
    zi19_copy(place->main_id, 48, main_id ? main_id : L"");
    zi19_copy(place->mirror_id, 48, mirror_id ? mirror_id : L"");
}

int zi19_should_continue(const Zi19Place *place, const wchar_t *main_id, const wchar_t *mirror_id) {
    if (!place) {
        return 1;
    }
    if (!zi19_eq(place->main_id, main_id) || !zi19_eq(place->mirror_id, mirror_id)) {
        return 0;
    }
    return !place->finished;
}

int zi19_step(const wchar_t *folder, const Zi19Place *place) {
    wchar_t here[ZI19_PATH];
    wchar_t saved[ZI19_PATH];

    if (!place) {
        return ZI19_STEP_COPY;
    }
    zi19_copy(here, ZI19_PATH, folder ? folder : L"");
    zi19_copy(saved, ZI19_PATH, place->folder);
    zi19_slash(here);
    zi19_slash(saved);
    if (!saved[0]) {
        return ZI19_STEP_COPY;
    }
    if (zi19_eq(here, saved)) {
        if (place->subtree_done) {
            return ZI19_STEP_SKIP_TREE;
        }
        if (place->files_done) {
            return ZI19_STEP_SKIP_FILES;
        }
        return ZI19_STEP_RESUME;
    }
    if (wcsncmp(saved, here, wcslen(here)) == 0 && saved[wcslen(here)] == L'/') {
        return ZI19_STEP_SKIP_FILES;
    }
    if (wcsncmp(here, saved, wcslen(saved)) == 0 && here[wcslen(saved)] == L'/') {
        if (place->subtree_done || !place->files_done) {
            return ZI19_STEP_SKIP_TREE;
        }
        return ZI19_STEP_COPY;
    }
    if (wcscmp(here, saved) < 0) {
        return ZI19_STEP_SKIP_TREE;
    }
    return ZI19_STEP_COPY;
}

int zi19_skip_file(const wchar_t *name, const Zi19Place *place, const wchar_t *folder) {
    if (!name || !place || zi19_step(folder, place) != ZI19_STEP_RESUME) {
        return 0;
    }
    return wcscmp(name, place->file) < 0 || wcscmp(name, place->file) == 0;
}

int zi19_orphan_path(const wchar_t *relative, int on_main, const wchar_t *recovered_main) {
    wchar_t path[ZI19_PATH];

    if (!relative) {
        return 0;
    }
    zi19_copy(path, ZI19_PATH, relative);
    zi19_slash(path);
    if (wcsncmp(path, L"Photos/", 7) != 0) {
        return 0;
    }
    if (on_main) {
        return 0;
    }
    if (recovered_main && recovered_main[0]) {
        return 0;
    }
    return 1;
}

int zi19_follow(int updated, int timed_out, int unsupported, int offline, int refused) {
    if (updated || timed_out) {
        return ZI19_FOLLOW_KEPT;
    }
    if (unsupported || offline) {
        return ZI19_FOLLOW_RESCAN;
    }
    if (refused) {
        return ZI19_FOLLOW_LEFT;
    }
    return ZI19_FOLLOW_LEFT;
}

int zi19_self_check(void) {
    int failed = 0;
    int year = 0;
    int month = 0;
    int day = 0;
    wchar_t dest[ZI19_PATH];
    const wchar_t *kids[] = {L"1999-05-23 My biker event", L"1999-05-24"};
    const wchar_t *two[] = {L"1999-05-23", L"1999-05-23 Second"};
    const wchar_t *taken[] = {L"Server", L"Server 2"};
    const wchar_t *names[] = {L"photo.jpg", L"photo-2.jpg"};
    const wchar_t *paths[] = {L"Photos/1999/photo.jpg"};
    Zi19Server rows[2];
    Zi19Place place;
    char role[256];

    if (!zi19_needs_update(NULL) || !zi19_needs_update(L"") || !zi19_needs_update(L"1.9.1")) {
        failed++;
    }
    if (zi19_needs_update(ZI19_VERSION) || zi19_replace_allowed(1) || zi19_replace_allowed(-1) ||
        !zi19_replace_allowed(0)) {
        failed++;
    }
    if (!zi19_parse_day(L"1999-05-23 My biker event", &year, &month, &day) || year != 1999 ||
        month != 5 || day != 23) {
        failed++;
    }
    if (zi19_parse_day(L"1999:02:31", &year, &month, &day) || !zi19_parse_day(L"2000:02:29", &year, &month, &day) ||
        !zi19_valid_day(2000, 2, 29) || zi19_valid_day(1900, 2, 29)) {
        failed++;
    }
    if (!zi19_matches_day(L"1999-05-23", L"1999-05-23") ||
        !zi19_matches_day(L"1999-05-23 My biker event", L"1999-05-23") ||
        zi19_matches_day(L"1999-05-23 ", L"1999-05-23") ||
        zi19_matches_day(L"1999-05-23x", L"1999-05-23")) {
        failed++;
    }
    if (zi19_dated_folder(1999, 5, 23, kids, 1, dest, ZI19_PATH) != 1 ||
        wcscmp(dest, L"Photos/1999/1999-05-23 My biker event") != 0) {
        failed++;
    }
    if (zi19_dated_folder(1999, 5, 23, NULL, 0, dest, ZI19_PATH) != 1 ||
        wcscmp(dest, L"Photos/1999/1999-05-23") != 0) {
        failed++;
    }
    if (zi19_dated_folder(1999, 5, 23, two, 2, dest, ZI19_PATH) != 0) {
        failed++;
    }
    if (!zi19_already_placed(L"Photos\\1999\\1999-05-23 My biker event\\a.jpg", 1999, 5, 23) ||
        zi19_already_placed(L"Photos/1999/1999-05-24/a.jpg", 1999, 5, 23)) {
        failed++;
    }
    if (!zi19_unique_name(L"Server", taken, 2, dest, ZI19_PATH) || wcscmp(dest, L"Server 3") != 0) {
        failed++;
    }
    if (!zi19_clean_nas(L"/volume1/BackupData", dest, ZI19_PATH) || zi19_clean_nas(L"/volume1/../x", dest, ZI19_PATH) ||
        zi19_clean_nas(L"//volume1", dest, ZI19_PATH)) {
        failed++;
    }
    if (!zi19_suggested_nas(L"/Volumes/BackupData/PhotoVideoAudio", L"/Volumes/BackupData", dest, ZI19_PATH) ||
        wcscmp(dest, L"/volume1/BackupData/PhotoVideoAudio") != 0) {
        failed++;
    }
    if (!zi19_beside_name(L"photo.jpg", names, 2, dest, ZI19_PATH) || wcscmp(dest, L"photo-3.jpg") != 0) {
        failed++;
    }
    if (!zi19_beside_path(L"Photos/1999/photo.jpg", paths, 1, dest, ZI19_PATH) ||
        wcscmp(dest, L"Photos/1999/photo-2.jpg") != 0) {
        failed++;
    }
    if (!zi19_beside_sidecar(L"Photos/1999/photo.jpg", L"Photos/1999/photo-2.jpg",
                             L"Photos/1999/photo.zimg", dest, ZI19_PATH) ||
        wcscmp(dest, L"Photos/1999/photo-2.zimg") != 0) {
        failed++;
    }
    if (zi19_frame(1, 0) != ZI19_FRAME_RED || zi19_frame(1, 1) != ZI19_FRAME_PURPLE ||
        zi19_frame(0, 1) != ZI19_FRAME_GREEN || zi19_frame(0, 0) != ZI19_FRAME_NONE) {
        failed++;
    }
    if (!zi19_role_text("listen: \"0.0.0.0:8742\"\nrole: \"main\"\n", "mirror", role, sizeof role) ||
        !strstr(role, "role: \"mirror\"") || strstr(role, "role: \"main\"")) {
        failed++;
    }
    if (!zi19_role_text("listen: \"0.0.0.0:8742\"\nrole: \"mirror\"\n", "", role, sizeof role) ||
        strstr(role, "role:")) {
        failed++;
    }
    memset(rows, 0, sizeof rows);
    zi19_copy(rows[0].id, 48, L"a");
    zi19_copy(rows[0].name, 96, L"Office");
    zi19_copy(rows[1].id, 48, L"b");
    zi19_copy(rows[1].name, 96, L"Cabin");
    if (!zi19_link(rows, 2, L"a", L"b") || wcscmp(rows[0].duty, L"main") != 0 ||
        wcscmp(rows[1].duty, L"mirror") != 0 || wcscmp(rows[1].follows, L"a") != 0) {
        failed++;
    }
    zi19_menu_title(&rows[1], 1, dest, ZI19_PATH);
    if (!wcsstr(dest, L"Cabin") || !wcsstr(dest, L"Mirror") || !wcsstr(dest, L"\u2713")) {
        failed++;
    }
    zi19_unlink(rows, 2);
    if (rows[0].duty[0] || rows[1].follows[0]) {
        failed++;
    }
    zi19_place_empty(&place, L"a", L"b");
    zi19_copy(place.folder, ZI19_PATH, L"Photos/1999");
    zi19_copy(place.file, ZI19_PATH, L"b.jpg");
    if (zi19_step(L"Photos/1998", &place) != ZI19_STEP_SKIP_TREE ||
        zi19_step(L"Photos/1999", &place) != ZI19_STEP_RESUME ||
        !zi19_skip_file(L"a.jpg", &place, L"Photos/1999") ||
        zi19_skip_file(L"c.jpg", &place, L"Photos/1999")) {
        failed++;
    }
    if (!zi19_should_continue(NULL, L"a", L"b") || zi19_should_continue(&place, L"no", L"b")) {
        failed++;
    }
    place.finished = 1;
    if (zi19_should_continue(&place, L"a", L"b")) {
        failed++;
    }
    if (!zi19_orphan_path(L"Photos/1999/a.jpg", 0, NULL) || zi19_orphan_path(L"Photos/1999/a.jpg", 1, NULL) ||
        zi19_orphan_path(L"Photos/1999/a.jpg", 0, L"Photos/1999/a-2.jpg")) {
        failed++;
    }
    if (zi19_follow(1, 0, 0, 0, 0) != ZI19_FOLLOW_KEPT ||
        zi19_follow(0, 0, 1, 0, 0) != ZI19_FOLLOW_RESCAN ||
        zi19_follow(0, 0, 0, 0, 1) != ZI19_FOLLOW_LEFT) {
        failed++;
    }
    return failed;
}
