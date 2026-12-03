#include <winsock2.h>
#include <ws2tcpip.h>

#include "servers.h"

#include "helper.h"
#include "level19.h"

#include <shlobj.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static Zi19Server g_rows[ZI19_MAX_SERVERS];
static int g_count;
static int g_active;
static volatile LONG g_mirror_stop;

static void zi_copy_cap(wchar_t *dest, size_t cap, const wchar_t *src) {
    if (!dest || cap == 0) {
        return;
    }
    if (!src) {
        dest[0] = L'\0';
        return;
    }
    wcsncpy_s(dest, cap, src, _TRUNCATE);
}

static void zi_local_dir(wchar_t *dest, size_t cap) {
    wchar_t *local = NULL;

    dest[0] = L'\0';
    if (SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_LocalAppData, 0, NULL, &local)) && local) {
        swprintf_s(dest, cap, L"%s\\ZImageWin", local);
        CreateDirectoryW(dest, NULL);
        CoTaskMemFree(local);
    }
}

static void zi_servers_path(wchar_t *dest, size_t cap) {
    zi_local_dir(dest, cap);
    if (dest[0]) {
        wcscat_s(dest, cap, L"\\servers.txt");
    }
}

static void zi_slash_to_back(wchar_t *text) {
    while (text && *text) {
        if (*text == L'/') {
            *text = L'\\';
        }
        text++;
    }
}

static void zi_back_to_slash(wchar_t *text) {
    while (text && *text) {
        if (*text == L'\\') {
            *text = L'/';
        }
        text++;
    }
}

static int zi_field(wchar_t **cursor, wchar_t *dest, size_t cap) {
    wchar_t *start;
    wchar_t *end;
    size_t n;

    if (!cursor || !*cursor) {
        return 0;
    }
    start = *cursor;
    end = wcschr(start, L'\t');
    if (!end) {
        end = start + wcslen(start);
        *cursor = end;
    } else {
        *cursor = end + 1;
    }
    n = (size_t)(end - start);
    if (n >= cap) {
        n = cap - 1;
    }
    memcpy(dest, start, n * sizeof(wchar_t));
    dest[n] = L'\0';
    return 1;
}

static void zi_servers_save(void) {
    wchar_t path[MAX_PATH];
    FILE *file;
    int i;

    zi_servers_path(path, MAX_PATH);
    if (!path[0] || _wfopen_s(&file, path, L"wt, ccs=UTF-8") != 0 || !file) {
        return;
    }
    fwprintf(file, L"active\t%d\n", g_active);
    for (i = 0; i < g_count; i++) {
        fwprintf(file, L"%s\t%s\t%s\t%s\t%s\t%s\t%s\n", g_rows[i].id, g_rows[i].name, g_rows[i].unc,
                 g_rows[i].host, g_rows[i].nas, g_rows[i].duty, g_rows[i].follows);
    }
    fclose(file);
}

static void zi_servers_load(void) {
    wchar_t path[MAX_PATH];
    FILE *file;
    wchar_t line[1200];

    g_count = 0;
    g_active = 0;
    zi_servers_path(path, MAX_PATH);
    if (!path[0] || _wfopen_s(&file, path, L"rt, ccs=UTF-8") != 0 || !file) {
        return;
    }
    while (fgetws(line, 1200, file) && g_count < ZI19_MAX_SERVERS) {
        wchar_t *cursor = line;
        size_t n = wcslen(line);

        while (n > 0 && (line[n - 1] == L'\n' || line[n - 1] == L'\r')) {
            line[--n] = L'\0';
        }
        if (wcsncmp(line, L"active\t", 7) == 0) {
            g_active = _wtoi(line + 7);
            continue;
        }
        if (!zi_field(&cursor, g_rows[g_count].id, 48)) {
            continue;
        }
        zi_field(&cursor, g_rows[g_count].name, 96);
        zi_field(&cursor, g_rows[g_count].unc, ZI19_PATH);
        zi_field(&cursor, g_rows[g_count].host, 64);
        zi_field(&cursor, g_rows[g_count].nas, ZI19_PATH);
        zi_field(&cursor, g_rows[g_count].duty, 16);
        zi_field(&cursor, g_rows[g_count].follows, 48);
        if (g_rows[g_count].id[0] && g_rows[g_count].unc[0]) {
            g_count++;
        }
    }
    fclose(file);
    if (g_active < 0 || g_active >= g_count) {
        g_active = 0;
    }
}

static const Zi19Server *zi_peer_of(const Zi19Server *row) {
    int i;

    if (!row) {
        return NULL;
    }
    for (i = 0; i < g_count; i++) {
        if (wcscmp(row->duty, L"main") == 0 && wcscmp(g_rows[i].duty, L"mirror") == 0 &&
            wcscmp(g_rows[i].follows, row->id) == 0) {
            return &g_rows[i];
        }
        if (wcscmp(row->duty, L"mirror") == 0 && wcscmp(g_rows[i].id, row->follows) == 0) {
            return &g_rows[i];
        }
    }
    return NULL;
}

static void zi_servers_apply(ZiApp *app) {
    const Zi19Server *row;
    const Zi19Server *peer;

    if (!app) {
        return;
    }
    app->mirror_locked = 0;
    app->mirror_peer[0] = L'\0';
    app->server_id[0] = L'\0';
    if (g_count < 1) {
        return;
    }
    row = &g_rows[g_active];
    zi_copy_cap(app->server_id, 48, row->id);
    if (row->unc[0]) {
        zi_copy_cap(app->library_root, MAX_PATH, row->unc);
    }
    if (row->host[0]) {
        zi_copy_cap(app->helper_host, 64, row->host);
        zi_helper_set_host(row->host);
    }
    app->mirror_locked = wcscmp(row->duty, L"mirror") == 0;
    peer = zi_peer_of(row);
    if (peer) {
        zi_copy_cap(app->mirror_peer, MAX_PATH, peer->unc);
    }
}

void zi_servers_init(ZiApp *app) {
    zi_servers_load();
    zi_servers_apply(app);
}

void zi_servers_shutdown(void) {
    InterlockedExchange(&g_mirror_stop, 1);
}

void zi_servers_ensure(ZiApp *app) {
    const wchar_t *leaf;

    if (!app || g_count > 0 || !app->library_root[0]) {
        return;
    }
    leaf = wcsrchr(app->library_root, L'\\');
    leaf = (leaf && leaf[1]) ? leaf + 1 : L"Server";
    zi_copy_cap(g_rows[0].id, 48, L"primary");
    zi_copy_cap(g_rows[0].name, 96, leaf);
    zi_copy_cap(g_rows[0].unc, ZI19_PATH, app->library_root);
    zi_copy_cap(g_rows[0].host, 64, app->helper_host[0] ? app->helper_host : ZI_HELPER_HOST);
    g_rows[0].nas[0] = L'\0';
    g_rows[0].duty[0] = L'\0';
    g_rows[0].follows[0] = L'\0';
    g_count = 1;
    g_active = 0;
    zi_servers_save();
    zi_servers_apply(app);
}

int zi_servers_blocks_edit(const ZiApp *app) {
    return app && app->source_server && app->mirror_locked;
}

void zi_servers_menu(const ZiApp *app, HMENU menu) {
    int i;

    if (!menu) {
        return;
    }
    for (i = 0; i < g_count; i++) {
        wchar_t title[160];

        zi19_menu_title(&g_rows[i], i == g_active, title, 160);
        AppendMenuW(menu, MF_STRING | (i == g_active ? MF_CHECKED : 0), (UINT_PTR)(ZI_CMD_SERVER0 + i), title);
    }
    if (g_count > 0) {
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    }
    AppendMenuW(menu, MF_STRING, ZI_CMD_ADD_SERVER, L"Add Server");
    AppendMenuW(menu, MF_STRING, ZI_CMD_UPDATE_HELPER, L"Update Helper");
    AppendMenuW(menu, MF_STRING, ZI_CMD_UNINSTALL_HELPER, L"Uninstall Helper");
    AppendMenuW(menu, MF_STRING | (g_count > 0 ? MF_ENABLED : MF_GRAYED), ZI_CMD_FORGET_SERVER, L"Forget Server");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    for (i = 0; i < g_count; i++) {
        wchar_t title[160];

        if (i == g_active) {
            continue;
        }
        swprintf_s(title, 160, L"Mirror with %s", g_rows[i].name);
        AppendMenuW(menu, MF_STRING, (UINT_PTR)(ZI_CMD_MIRROR0 + i), title);
    }
    AppendMenuW(menu, MF_STRING | (g_count > 1 ? MF_ENABLED : MF_GRAYED), ZI_CMD_MIRROR_UNLINK, L"Unlink");
    AppendMenuW(menu, MF_STRING | (app && app->mirror_peer[0] ? MF_ENABLED : MF_GRAYED), ZI_CMD_MIRROR_START,
                L"Start mirroring");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
}

static int zi_new_id(wchar_t *dest, size_t cap) {
    return swprintf_s(dest, cap, L"s%08lX", GetTickCount()) > 0;
}

int zi_servers_add(ZiApp *app, const wchar_t *unc, const wchar_t *name, const wchar_t *host) {
    const wchar_t *taken[ZI19_MAX_SERVERS];
    wchar_t unique[96];
    int i;

    if (!app || !unc || !unc[0] || g_count >= ZI19_MAX_SERVERS) {
        if (app) {
            zi_copy_cap(app->notice, 192, L"That server was not added.");
        }
        return ZI_SERVER_DONE;
    }
    for (i = 0; i < g_count; i++) {
        if (_wcsicmp(g_rows[i].unc, unc) == 0) {
            g_active = i;
            zi_servers_save();
            zi_servers_apply(app);
            zi_copy_cap(app->notice, 192, L"That folder is already a server.");
            return ZI_SERVER_DONE | ZI_SERVER_RELOAD;
        }
        taken[i] = g_rows[i].name;
    }
    if (!zi19_unique_name(name && name[0] ? name : L"Server", taken, g_count, unique, 96)) {
        return ZI_SERVER_DONE;
    }
    memset(&g_rows[g_count], 0, sizeof g_rows[g_count]);
    zi_new_id(g_rows[g_count].id, 48);
    zi_copy_cap(g_rows[g_count].name, 96, unique);
    zi_copy_cap(g_rows[g_count].unc, ZI19_PATH, unc);
    zi_copy_cap(g_rows[g_count].host, 64, host && host[0] ? host : ZI_HELPER_HOST);
    g_active = g_count;
    g_count++;
    zi_servers_save();
    zi_servers_apply(app);
    swprintf_s(app->notice, 192, L"Added %s.", unique);
    return ZI_SERVER_DONE | ZI_SERVER_RELOAD;
}

static int zi_port_open(const wchar_t *host) {
    WSADATA data;
    SOCKET sock;
    struct sockaddr_in addr;
    u_long nb = 1;
    fd_set set;
    struct timeval wait;
    int rc;

    if (!host || !host[0] || WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        return -1;
    }
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(ZI_HELPER_PORT);
    if (InetPtonW(AF_INET, host, &addr.sin_addr) != 1) {
        WSACleanup();
        return -1;
    }
    sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (sock == INVALID_SOCKET) {
        WSACleanup();
        return -1;
    }
    ioctlsocket(sock, FIONBIO, &nb);
    rc = connect(sock, (struct sockaddr *)&addr, sizeof addr);
    if (rc == 0) {
        closesocket(sock);
        WSACleanup();
        return 1;
    }
    if (WSAGetLastError() == WSAECONNREFUSED) {
        closesocket(sock);
        WSACleanup();
        return 0;
    }
    if (WSAGetLastError() != WSAEWOULDBLOCK && WSAGetLastError() != WSAEINPROGRESS) {
        closesocket(sock);
        WSACleanup();
        return -1;
    }
    FD_ZERO(&set);
    FD_SET(sock, &set);
    wait.tv_sec = 3;
    wait.tv_usec = 0;
    rc = select(0, NULL, &set, NULL, &wait);
    if (rc > 0) {
        int err = 0;
        int len = sizeof err;

        getsockopt(sock, SOL_SOCKET, SO_ERROR, (char *)&err, &len);
        closesocket(sock);
        WSACleanup();
        if (err == 0) {
            return 1;
        }
        if (err == WSAECONNREFUSED) {
            return 0;
        }
        return -1;
    }
    closesocket(sock);
    WSACleanup();
    return -1;
}

static int zi_find_binary(const wchar_t *leaf, wchar_t *dest, size_t cap) {
    wchar_t exe[MAX_PATH];
    wchar_t dir[MAX_PATH];
    wchar_t *slash;

    dest[0] = L'\0';
    if (!GetModuleFileNameW(NULL, exe, MAX_PATH)) {
        return 0;
    }
    zi_copy_cap(dir, MAX_PATH, exe);
    slash = wcsrchr(dir, L'\\');
    if (!slash) {
        return 0;
    }
    *slash = L'\0';
    swprintf_s(dest, cap, L"%s\\%s", dir, leaf);
    if (GetFileAttributesW(dest) != INVALID_FILE_ATTRIBUTES) {
        return 1;
    }
    swprintf_s(dest, cap, L"%s\\helper-linux\\%s", dir, leaf);
    if (GetFileAttributesW(dest) != INVALID_FILE_ATTRIBUTES) {
        return 1;
    }
    swprintf_s(dest, cap, L"%s\\..\\..\\helper-linux\\%s", dir, leaf);
    if (GetFileAttributesW(dest) != INVALID_FILE_ATTRIBUTES) {
        return 1;
    }
    dest[0] = L'\0';
    return 0;
}

static const char *k_helper_script =
    "#!/bin/sh\n"
    "set -e\n"
    "HERE=$(CDPATH= cd -- \"$(dirname \"$0\")\" && pwd)\n"
    "ROOT=$(CDPATH= cd -- \"$HERE/../..\" && pwd)\n"
    "CATALOG=\"$ROOT/.zimage/catalog\"\n"
    "mkdir -p \"$CATALOG\"\n"
    "chattr +C \"$CATALOG\" 2>/dev/null || true\n"
    "ARCH=$(uname -m)\n"
    "case \"$ARCH\" in\n"
    "  aarch64|arm64) BIN=\"$HERE/zimage-helper-aarch64\" ;;\n"
    "  x86_64|amd64) BIN=\"$HERE/zimage-helper-x86_64\" ;;\n"
    "  *) echo \"ZImager has no helper for CPU $ARCH.\" >&2; exit 1 ;;\n"
    "esac\n"
    "if [ ! -f \"$ROOT/.zimage/config.yaml\" ]; then\n"
    "  cat > \"$ROOT/.zimage/config.yaml\" << EOF\n"
    "listen: \"0.0.0.0:8742\"\n"
    "library_root_local: \"$ROOT\"\n"
    "scope_relative: \"Photos\"\n"
    "cache_operating_bytes: 200000000000\n"
    "cache_hard_bytes: 1000000000000\n"
    "EOF\n"
    "fi\n"
    "chmod 0700 \"$BIN\" 2>/dev/null || true\n"
    "export GOMEMLIMIT=160MiB\n"
    "exec \"$BIN\" -config \"$ROOT/.zimage/config.yaml\"\n";

static int zi_read_version(const wchar_t *root, wchar_t *dest, size_t cap) {
    wchar_t path[MAX_PATH];
    FILE *file;
    wchar_t line[64];

    dest[0] = L'\0';
    swprintf_s(path, MAX_PATH, L"%s\\.zimage\\bin\\VERSION", root);
    if (_wfopen_s(&file, path, L"rt") != 0 || !file) {
        return 0;
    }
    if (fgetws(line, 64, file)) {
        size_t n = wcslen(line);
        while (n > 0 && (line[n - 1] == L'\n' || line[n - 1] == L'\r' || line[n - 1] == L' ')) {
            line[--n] = L'\0';
        }
        zi_copy_cap(dest, cap, line);
    }
    fclose(file);
    return dest[0] != L'\0';
}

static int zi_write_role(const wchar_t *root, const char *role) {
    wchar_t version[32];
    wchar_t path[MAX_PATH];
    FILE *file;
    char text[8192];
    char next[8192];
    size_t n;

    if (!zi_read_version(root, version, 32) || wcscmp(version, ZI19_VERSION) != 0) {
        return 0;
    }
    swprintf_s(path, MAX_PATH, L"%s\\.zimage\\config.yaml", root);
    if (_wfopen_s(&file, path, L"rb") != 0 || !file) {
        return -1;
    }
    n = fread(text, 1, sizeof text - 1, file);
    fclose(file);
    text[n] = '\0';
    if (!zi19_role_text(text, role, next, sizeof next)) {
        return -1;
    }
    if (strcmp(text, next) == 0) {
        return 1;
    }
    if (_wfopen_s(&file, path, L"wb") != 0 || !file) {
        return -1;
    }
    fwrite(next, 1, strlen(next), file);
    fclose(file);
    return 1;
}

static int zi_install_helper(ZiApp *app, const wchar_t *root) {
    wchar_t bin[MAX_PATH];
    wchar_t arm_src[MAX_PATH];
    wchar_t intel_src[MAX_PATH];
    wchar_t dest[MAX_PATH];
    FILE *file;
    int listening;

    if (!root || !root[0]) {
        zi_copy_cap(app->notice, 192, L"Choose a server folder first.");
        return 0;
    }
    listening = zi_port_open(app->helper_host);
    if (!zi19_replace_allowed(listening)) {
        zi_copy_cap(app->notice, 192, L"Update Helper waits until TCP port 8742 refuses a connection.");
        return 0;
    }
    if (!zi_find_binary(L"zimage-helper-aarch64", arm_src, MAX_PATH) ||
        !zi_find_binary(L"zimage-helper-x86_64", intel_src, MAX_PATH)) {
        zi_copy_cap(app->notice, 192,
                    L"The Linux helper binaries are not beside ZImager.exe.");
        return 0;
    }
    swprintf_s(bin, MAX_PATH, L"%s\\.zimage\\bin", root);
    CreateDirectoryW(root, NULL);
    swprintf_s(dest, MAX_PATH, L"%s\\.zimage", root);
    CreateDirectoryW(dest, NULL);
    CreateDirectoryW(bin, NULL);
    swprintf_s(dest, MAX_PATH, L"%s\\zimage-helper-aarch64", bin);
    if (!CopyFileW(arm_src, dest, FALSE)) {
        zi_copy_cap(app->notice, 192, L"The ARM64 helper could not be copied.");
        return 0;
    }
    swprintf_s(dest, MAX_PATH, L"%s\\zimage-helper-x86_64", bin);
    if (!CopyFileW(intel_src, dest, FALSE)) {
        zi_copy_cap(app->notice, 192, L"The x64 helper could not be copied.");
        return 0;
    }
    swprintf_s(dest, MAX_PATH, L"%s\\zimage-helper", bin);
    if (_wfopen_s(&file, dest, L"wb") == 0 && file) {
        fwrite(k_helper_script, 1, strlen(k_helper_script), file);
        fclose(file);
    }
    swprintf_s(dest, MAX_PATH, L"%s\\VERSION", bin);
    if (_wfopen_s(&file, dest, L"wb") == 0 && file) {
        fwrite("1.9.2\n", 1, 6, file);
        fclose(file);
    }
    zi_copy_cap(app->notice, 192, L"Helper 1.9.2 is on the share. Start it from DSM after the port stays closed.");
    return 1;
}

static void zi_uninstall_helper(ZiApp *app, const wchar_t *root) {
    static const wchar_t *names[] = {L"zimage-helper", L"zimage-helper-aarch64", L"zimage-helper-x86_64", L"VERSION"};
    int i;
    int listening;

    if (!root || !root[0]) {
        return;
    }
    listening = zi_port_open(app->helper_host);
    if (!zi19_replace_allowed(listening)) {
        zi_copy_cap(app->notice, 192, L"Uninstall Helper waits until TCP port 8742 refuses a connection.");
        return;
    }
    for (i = 0; i < 4; i++) {
        wchar_t path[MAX_PATH];

        swprintf_s(path, MAX_PATH, L"%s\\.zimage\\bin\\%s", root, names[i]);
        DeleteFileW(path);
    }
    zi_copy_cap(app->notice, 192, L"The helper programs and VERSION were removed. The catalog and photos stay.");
}

static int zi_relative(const wchar_t *root, const wchar_t *full, wchar_t *dest, size_t cap) {
    size_t n;

    if (!root || !full || !dest) {
        return 0;
    }
    n = wcslen(root);
    if (_wcsnicmp(full, root, n) != 0) {
        return 0;
    }
    if (full[n] == L'\\' || full[n] == L'/') {
        n++;
    }
    zi_copy_cap(dest, cap, full + n);
    zi_back_to_slash(dest);
    return dest[0] != L'\0';
}

static void zi_abs_from_rel(const wchar_t *root, const wchar_t *rel, wchar_t *dest, size_t cap) {
    wchar_t copy[ZI19_PATH];

    zi_copy_cap(copy, ZI19_PATH, rel);
    zi_slash_to_back(copy);
    swprintf_s(dest, cap, L"%s\\%s", root, copy);
}

void zi_servers_mark_orphans(ZiApp *app) {
    int i;

    if (!app) {
        return;
    }
    for (i = 0; i < app->file_count; i++) {
        wchar_t rel[ZI19_PATH];
        wchar_t main_path[MAX_PATH];
        int on_main = 0;

        app->files[i].orphan = 0;
        if (!app->source_server || !app->mirror_locked || !app->mirror_peer[0]) {
            continue;
        }
        if (!zi_relative(app->library_root, app->files[i].path, rel, ZI19_PATH)) {
            continue;
        }
        zi_abs_from_rel(app->mirror_peer, rel, main_path, MAX_PATH);
        on_main = GetFileAttributesW(main_path) != INVALID_FILE_ATTRIBUTES;
        app->files[i].orphan = zi19_orphan_path(rel, on_main, NULL);
    }
}

int zi_servers_edit_library(ZiApp *app, int index, wchar_t *opened, size_t cap) {
    wchar_t rel[ZI19_PATH];
    wchar_t main_path[MAX_PATH];
    int main_index = -1;
    int i;

    if (opened && cap) {
        opened[0] = L'\0';
    }
    if (!app || index < 0 || index >= app->file_count || !app->mirror_locked) {
        return 0;
    }
    for (i = 0; i < g_count; i++) {
        if (wcscmp(g_rows[i].duty, L"main") == 0) {
            main_index = i;
            break;
        }
    }
    if (main_index < 0 || !zi_relative(app->library_root, app->files[index].path, rel, ZI19_PATH)) {
        zi_copy_cap(app->notice, 192, L"The main server is not linked.");
        return ZI_SERVER_DONE;
    }
    g_active = main_index;
    zi_servers_save();
    zi_servers_apply(app);
    zi_abs_from_rel(app->library_root, rel, main_path, MAX_PATH);
    if (GetFileAttributesW(main_path) == INVALID_FILE_ATTRIBUTES) {
        zi_copy_cap(app->notice, 192, L"That photo is not on the main server.");
        return ZI_SERVER_DONE | ZI_SERVER_RELOAD;
    }
    if (opened && cap) {
        zi_copy_cap(opened, cap, main_path);
    }
    zi_copy_cap(app->notice, 192, L"Opened the main server.");
    return ZI_SERVER_DONE | ZI_SERVER_RELOAD;
}

int zi_servers_recover(ZiApp *app, int index) {
    wchar_t rel[ZI19_PATH];
    wchar_t dest_rel[ZI19_PATH];
    wchar_t dest[MAX_PATH];
    wchar_t folder[MAX_PATH];
    const wchar_t *taken[256];
    wchar_t taken_store[256][ZI19_PATH];
    int taken_count = 0;
    WIN32_FIND_DATAW found;
    HANDLE search;
    wchar_t pattern[MAX_PATH];

    if (!app || !app->mirror_locked || !app->mirror_peer[0] || index < 0 || index >= app->file_count) {
        return 0;
    }
    if (!app->files[index].orphan) {
        zi_copy_cap(app->notice, 192, L"That photo is already on the main server.");
        return ZI_SERVER_DONE;
    }
    if (!zi_relative(app->library_root, app->files[index].path, rel, ZI19_PATH)) {
        return 0;
    }
    zi_abs_from_rel(app->mirror_peer, rel, folder, MAX_PATH);
    {
        wchar_t *slash = wcsrchr(folder, L'\\');
        if (slash) {
            *slash = L'\0';
        }
    }
    swprintf_s(pattern, MAX_PATH, L"%s\\*", folder);
    search = FindFirstFileW(pattern, &found);
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(found.cFileName, L".") == 0 || wcscmp(found.cFileName, L"..") == 0) {
                continue;
            }
            if (taken_count < 256) {
                wchar_t parent[ZI19_PATH];
                zi_copy_cap(parent, ZI19_PATH, rel);
                {
                    wchar_t *leaf = wcsrchr(parent, L'/');
                    if (!leaf) {
                        leaf = wcsrchr(parent, L'\\');
                    }
                    if (leaf) {
                        *leaf = L'\0';
                    }
                }
                swprintf_s(taken_store[taken_count], ZI19_PATH, L"%s/%s", parent, found.cFileName);
                taken[taken_count] = taken_store[taken_count];
                taken_count++;
            }
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    if (!zi19_beside_path(rel, taken, taken_count, dest_rel, ZI19_PATH)) {
        zi_copy_cap(app->notice, 192, L"A free name was not found.");
        return ZI_SERVER_DONE;
    }
    zi_abs_from_rel(app->mirror_peer, dest_rel, dest, MAX_PATH);
    {
        wchar_t parent[MAX_PATH];
        wchar_t *slash;
        zi_copy_cap(parent, MAX_PATH, dest);
        slash = wcsrchr(parent, L'\\');
        if (slash) {
            *slash = L'\0';
            CreateDirectoryW(parent, NULL);
        }
    }
    if (!CopyFileW(app->files[index].path, dest, TRUE)) {
        zi_copy_cap(app->notice, 192, L"The photo could not be copied to the main server.");
        return ZI_SERVER_DONE;
    }
    {
        static const wchar_t *exts[] = {L"zimg", L"ztiff", L"zflat", L"zjpg"};
        int e;

        for (e = 0; e < 4; e++) {
            wchar_t side_src[MAX_PATH];
            wchar_t side_rel[ZI19_PATH];
            wchar_t side_dest_rel[ZI19_PATH];
            wchar_t side_dest[MAX_PATH];
            const wchar_t *dot = wcsrchr(app->files[index].path, L'.');

            if (!dot) {
                break;
            }
            swprintf_s(side_src, MAX_PATH, L"%.*s.%s", (int)(dot - app->files[index].path), app->files[index].path, exts[e]);
            if (GetFileAttributesW(side_src) == INVALID_FILE_ATTRIBUTES) {
                continue;
            }
            if (!zi_relative(app->library_root, side_src, side_rel, ZI19_PATH)) {
                continue;
            }
            if (!zi19_beside_sidecar(rel, dest_rel, side_rel, side_dest_rel, ZI19_PATH)) {
                continue;
            }
            zi_abs_from_rel(app->mirror_peer, side_dest_rel, side_dest, MAX_PATH);
            CopyFileW(side_src, side_dest, TRUE);
        }
    }
    swprintf_s(app->notice, 192, L"Recovered the photo on the main server.");
    app->files[index].orphan = 0;
    return ZI_SERVER_DONE;
}

static int zi_park_one(ZiApp *app, const wchar_t *path) {
    wchar_t removed[MAX_PATH];
    wchar_t dest[MAX_PATH];
    const wchar_t *leaf;
    int n;

    swprintf_s(removed, MAX_PATH, L"%s\\Photos\\_Removed", app->library_root);
    CreateDirectoryW(removed, NULL);
    leaf = wcsrchr(path, L'\\');
    leaf = (leaf && leaf[1]) ? leaf + 1 : path;
    swprintf_s(dest, MAX_PATH, L"%s\\%s", removed, leaf);
    if (GetFileAttributesW(dest) == INVALID_FILE_ATTRIBUTES && MoveFileW(path, dest)) {
        return 1;
    }
    for (n = 2; n <= 999; n++) {
        wchar_t stem[MAX_PATH];
        const wchar_t *dot = wcsrchr(leaf, L'.');

        zi_copy_cap(stem, MAX_PATH, leaf);
        if (dot && dot != leaf) {
            stem[dot - leaf] = L'\0';
            swprintf_s(dest, MAX_PATH, L"%s\\%s-%d%s", removed, stem, n, dot);
        } else {
            swprintf_s(dest, MAX_PATH, L"%s\\%s-%d", removed, leaf, n);
        }
        if (GetFileAttributesW(dest) != INVALID_FILE_ATTRIBUTES) {
            continue;
        }
        if (MoveFileW(path, dest)) {
            return 1;
        }
    }
    return 0;
}

int zi_servers_discard(ZiApp *app, int index, int all_on_page) {
    int i;
    int moved = 0;

    if (!app || !app->mirror_locked) {
        return 0;
    }
    for (i = 0; i < app->file_count; i++) {
        if (!app->files[i].orphan || app->files[i].video) {
            continue;
        }
        if (!all_on_page && i != index) {
            continue;
        }
        if (zi_park_one(app, app->files[i].path)) {
            moved++;
        }
    }
    swprintf_s(app->notice, 192, L"Moved %d orphan%s to Photos\\_Removed on this server.", moved, moved == 1 ? L"" : L"s");
    return ZI_SERVER_DONE | ZI_SERVER_RELOAD;
}

static void zi_enqueue_op(const wchar_t *mirror_root, const wchar_t *kind, const wchar_t *from, const wchar_t *to) {
    wchar_t path[MAX_PATH];
    FILE *file;
    char kind_u[32];
    char from_u[ZI19_PATH];
    char to_u[ZI19_PATH];
    char existing[65536];
    size_t n = 0;

    swprintf_s(path, MAX_PATH, L"%s\\.zimage", mirror_root);
    CreateDirectoryW(path, NULL);
    swprintf_s(path, MAX_PATH, L"%s\\.zimage\\mirror-ops.json", mirror_root);
    WideCharToMultiByte(CP_UTF8, 0, kind, -1, kind_u, sizeof kind_u, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, from, -1, from_u, sizeof from_u, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, to, -1, to_u, sizeof to_u, NULL, NULL);
    if (_wfopen_s(&file, path, L"rb") == 0 && file) {
        n = fread(existing, 1, sizeof existing - 1, file);
        fclose(file);
    }
    existing[n] = '\0';
    if (_wfopen_s(&file, path, L"wb") != 0 || !file) {
        return;
    }
    if (n < 2 || existing[0] != '[') {
        fprintf(file, "[{\"kind\":\"%s\",\"from\":\"%s\",\"to\":\"%s\"}]", kind_u, from_u, to_u);
    } else {
        existing[n] = '\0';
        if (n > 0 && existing[n - 1] == '\n') {
            existing[--n] = '\0';
        }
        if (n > 0 && existing[n - 1] == ']') {
            existing[--n] = '\0';
        }
        if (n == 1) {
            fprintf(file, "%s{\"kind\":\"%s\",\"from\":\"%s\",\"to\":\"%s\"}]", existing, kind_u, from_u, to_u);
        } else {
            fprintf(file, "%s,{\"kind\":\"%s\",\"from\":\"%s\",\"to\":\"%s\"}]", existing, kind_u, from_u, to_u);
        }
    }
    fclose(file);
}

void zi_servers_after_rename(ZiApp *app, const wchar_t *from_path, const wchar_t *to_path, int folder) {
    wchar_t from_rel[ZI19_PATH];
    wchar_t to_rel[ZI19_PATH];
    wchar_t mirror_from[MAX_PATH];
    wchar_t mirror_to[MAX_PATH];
    const Zi19Server *row;

    if (!app || g_count < 1 || !from_path || !to_path) {
        return;
    }
    row = &g_rows[g_active];
    if (wcscmp(row->duty, L"main") != 0 || !app->mirror_peer[0]) {
        return;
    }
    if (!zi_relative(app->library_root, from_path, from_rel, ZI19_PATH) ||
        !zi_relative(app->library_root, to_path, to_rel, ZI19_PATH)) {
        return;
    }
    zi_enqueue_op(app->mirror_peer, folder ? L"folder" : L"file", from_rel, to_rel);
    zi_abs_from_rel(app->mirror_peer, from_rel, mirror_from, MAX_PATH);
    zi_abs_from_rel(app->mirror_peer, to_rel, mirror_to, MAX_PATH);
    if (GetFileAttributesW(mirror_from) != INVALID_FILE_ATTRIBUTES) {
        wchar_t parent[MAX_PATH];
        wchar_t *slash;
        zi_copy_cap(parent, MAX_PATH, mirror_to);
        slash = wcsrchr(parent, L'\\');
        if (slash) {
            *slash = L'\0';
            CreateDirectoryW(parent, NULL);
        }
        MoveFileW(mirror_from, mirror_to);
    }
    zi_write_role(app->mirror_peer, "mirror");
}

static int zi_same_size(const wchar_t *left, const wchar_t *right) {
    WIN32_FILE_ATTRIBUTE_DATA a;
    WIN32_FILE_ATTRIBUTE_DATA b;

    if (!GetFileAttributesExW(left, GetFileExInfoStandard, &a) ||
        !GetFileAttributesExW(right, GetFileExInfoStandard, &b)) {
        return 0;
    }
    return a.nFileSizeLow == b.nFileSizeLow && a.nFileSizeHigh == b.nFileSizeHigh;
}

typedef struct ZiWalk {
    wchar_t path[ZI19_PATH];
} ZiWalk;

typedef struct ZiEnt {
    wchar_t name[260];
    int dir;
} ZiEnt;

static int zi_ent_cmp(const void *left, const void *right) {
    return wcscmp(((const ZiEnt *)left)->name, ((const ZiEnt *)right)->name);
}

static int zi_walk_push(ZiWalk **stack, int *cap, int *top, const wchar_t *path) {
    if (*top >= *cap) {
        int next = *cap < 64 ? 64 : *cap * 2;
        ZiWalk *grown = (ZiWalk *)realloc(*stack, (size_t)next * sizeof(ZiWalk));

        if (!grown) {
            return 0;
        }
        *stack = grown;
        *cap = next;
    }
    zi_copy_cap((*stack)[*top].path, ZI19_PATH, path);
    (*top)++;
    return 1;
}

static int zi_json_grab(const char *json, const char *key, wchar_t *dest, size_t cap) {
    char pattern[80];
    const char *found;
    char tmp[ZI19_PATH * 3];
    size_t n = 0;

    dest[0] = L'\0';
    sprintf_s(pattern, sizeof pattern, "\"%s\":\"", key);
    found = strstr(json, pattern);
    if (!found) {
        return 0;
    }
    found += strlen(pattern);
    while (*found && *found != '"' && n + 1 < sizeof tmp) {
        tmp[n++] = *found++;
    }
    tmp[n] = 0;
    return MultiByteToWideChar(CP_UTF8, 0, tmp, -1, dest, (int)cap) > 0;
}

static void zi_progress_path(const wchar_t *root, wchar_t *dest, size_t cap) {
    swprintf_s(dest, cap, L"%s\\.zimage\\mirror-progress.json", root);
}

static void zi_save_place(const wchar_t *root, const Zi19Place *place) {
    wchar_t path[MAX_PATH];
    wchar_t dir[MAX_PATH];
    FILE *file;
    char main_id[160];
    char mirror_id[160];
    char folder[ZI19_PATH * 3];
    char file_name[ZI19_PATH * 3];

    swprintf_s(dir, MAX_PATH, L"%s\\.zimage", root);
    CreateDirectoryW(dir, NULL);
    zi_progress_path(root, path, MAX_PATH);
    WideCharToMultiByte(CP_UTF8, 0, place->main_id, -1, main_id, (int)sizeof main_id, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, place->mirror_id, -1, mirror_id, (int)sizeof mirror_id, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, place->folder, -1, folder, (int)sizeof folder, NULL, NULL);
    WideCharToMultiByte(CP_UTF8, 0, place->file, -1, file_name, (int)sizeof file_name, NULL, NULL);
    if (_wfopen_s(&file, path, L"wb") != 0 || !file) {
        return;
    }
    fprintf(file,
            "{\"mainID\":\"%s\",\"mirrorID\":\"%s\",\"folder\":\"%s\",\"file\":\"%s\","
            "\"filesDone\":%s,\"subtreeDone\":%s,\"finished\":%s,\"retry\":[]}\n",
            main_id, mirror_id, folder, file_name, place->files_done ? "true" : "false",
            place->subtree_done ? "true" : "false", place->finished ? "true" : "false");
    fclose(file);
}

static int zi_load_place(const wchar_t *root, Zi19Place *place) {
    wchar_t path[MAX_PATH];
    FILE *file;
    char text[8192];
    size_t n;
    Zi19Place loaded;

    zi_progress_path(root, path, MAX_PATH);
    if (_wfopen_s(&file, path, L"rb") != 0 || !file) {
        return 0;
    }
    n = fread(text, 1, sizeof text - 1, file);
    fclose(file);
    text[n] = 0;
    memset(&loaded, 0, sizeof loaded);
    zi_json_grab(text, "mainID", loaded.main_id, 48);
    zi_json_grab(text, "mirrorID", loaded.mirror_id, 48);
    zi_json_grab(text, "folder", loaded.folder, ZI19_PATH);
    zi_json_grab(text, "file", loaded.file, ZI19_PATH);
    loaded.files_done = strstr(text, "\"filesDone\":true") != NULL;
    loaded.subtree_done = strstr(text, "\"subtreeDone\":true") != NULL;
    loaded.finished = strstr(text, "\"finished\":true") != NULL;
    if (!zi19_should_continue(&loaded, place->main_id, place->mirror_id)) {
        return 0;
    }
    *place = loaded;
    return 1;
}

static DWORD WINAPI zi_mirror_thread(LPVOID param) {
    ZiApp *app = (ZiApp *)param;
    wchar_t main_root[MAX_PATH];
    wchar_t mirror_root[MAX_PATH];
    wchar_t main_id[48];
    wchar_t mirror_id[48];
    ZiWalk *stack = NULL;
    int cap = 0;
    int top = 0;
    int copied = 0;
    Zi19Place place;
    const Zi19Server *peer;
    HWND hwnd;

    if (!app) {
        return 0;
    }
    hwnd = app->hwnd;
    peer = zi_peer_of(&g_rows[g_active]);
    if (!peer) {
        return 0;
    }
    if (wcscmp(g_rows[g_active].duty, L"mirror") == 0) {
        zi_copy_cap(main_root, MAX_PATH, peer->unc);
        zi_copy_cap(mirror_root, MAX_PATH, g_rows[g_active].unc);
        zi_copy_cap(main_id, 48, peer->id);
        zi_copy_cap(mirror_id, 48, g_rows[g_active].id);
    } else {
        zi_copy_cap(main_root, MAX_PATH, g_rows[g_active].unc);
        zi_copy_cap(mirror_root, MAX_PATH, peer->unc);
        zi_copy_cap(main_id, 48, g_rows[g_active].id);
        zi_copy_cap(mirror_id, 48, peer->id);
    }
    zi19_place_empty(&place, main_id, mirror_id);
    zi_load_place(mirror_root, &place);
    zi_walk_push(&stack, &cap, &top, L"Photos");
    while (top > 0 && !g_mirror_stop) {
        wchar_t folder[ZI19_PATH];
        wchar_t pattern[MAX_PATH];
        wchar_t abs[MAX_PATH];
        WIN32_FIND_DATAW found;
        HANDLE search;
        int step;

        ZiEnt *ents = NULL;
        int ent_cap = 0;
        int ent_n = 0;
        int e;

        top--;
        zi_copy_cap(folder, ZI19_PATH, stack[top].path);
        step = zi19_step(folder, &place);
        if (step == ZI19_STEP_SKIP_TREE) {
            continue;
        }
        zi_abs_from_rel(main_root, folder, abs, MAX_PATH);
        swprintf_s(pattern, MAX_PATH, L"%s\\*", abs);
        search = FindFirstFileW(pattern, &found);
        if (search == INVALID_HANDLE_VALUE) {
            continue;
        }
        do {
            if (wcscmp(found.cFileName, L".") == 0 || wcscmp(found.cFileName, L"..") == 0 ||
                found.cFileName[0] == L'.' || (found.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) {
                continue;
            }
            if (ent_n >= ent_cap) {
                int next = ent_cap < 64 ? 64 : ent_cap * 2;
                ZiEnt *grown = (ZiEnt *)realloc(ents, (size_t)next * sizeof(ZiEnt));

                if (!grown) {
                    break;
                }
                ents = grown;
                ent_cap = next;
            }
            zi_copy_cap(ents[ent_n].name, 260, found.cFileName);
            ents[ent_n].dir = (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) ? 1 : 0;
            ent_n++;
        } while (FindNextFileW(search, &found) && !g_mirror_stop);
        FindClose(search);
        if (ent_n > 1) {
            qsort(ents, (size_t)ent_n, sizeof(ZiEnt), zi_ent_cmp);
        }
        if (step != ZI19_STEP_SKIP_FILES) {
            for (e = 0; e < ent_n && !g_mirror_stop; e++) {
                wchar_t child[ZI19_PATH];
                wchar_t src[MAX_PATH];
                wchar_t dst[MAX_PATH];

                if (ents[e].dir || zi19_skip_file(ents[e].name, &place, folder)) {
                    continue;
                }
                swprintf_s(child, ZI19_PATH, L"%s/%s", folder, ents[e].name);
                zi_abs_from_rel(main_root, child, src, MAX_PATH);
                zi_abs_from_rel(mirror_root, child, dst, MAX_PATH);
                if (!(GetFileAttributesW(dst) != INVALID_FILE_ATTRIBUTES && zi_same_size(src, dst))) {
                    wchar_t parent[MAX_PATH];
                    wchar_t *slash;

                    zi_copy_cap(parent, MAX_PATH, dst);
                    slash = wcsrchr(parent, L'\\');
                    if (slash) {
                        *slash = L'\0';
                        SHCreateDirectoryExW(NULL, parent, NULL);
                    }
                    if (!CopyFileW(src, dst, FALSE)) {
                        continue;
                    }
                    copied++;
                }
                zi_copy_cap(place.folder, ZI19_PATH, folder);
                zi_copy_cap(place.file, ZI19_PATH, ents[e].name);
                place.files_done = 0;
                zi_save_place(mirror_root, &place);
            }
            if (!g_mirror_stop) {
                place.files_done = 1;
                zi_copy_cap(place.folder, ZI19_PATH, folder);
                zi_save_place(mirror_root, &place);
            }
        }
        for (e = ent_n - 1; e >= 0; e--) {
            wchar_t child[ZI19_PATH];

            if (!ents[e].dir) {
                continue;
            }
            swprintf_s(child, ZI19_PATH, L"%s/%s", folder, ents[e].name);
            zi_walk_push(&stack, &cap, &top, child);
        }
        free(ents);
    }
    if (!g_mirror_stop) {
        place.finished = 1;
        place.subtree_done = 1;
        zi_save_place(mirror_root, &place);
    }
    free(stack);
    if (hwnd) {
        wchar_t *note = (wchar_t *)calloc(192, sizeof(wchar_t));
        if (note) {
            swprintf_s(note, 192, L"Mirroring copied %d file%s.", copied, copied == 1 ? L"" : L"s");
            if (!PostMessageW(app->hwnd, ZI_WM_MIRROR, 0, (LPARAM)note)) {
                free(note);
            }
        }
    }
    return 0;
}

static void zi_start_mirror(ZiApp *app) {
    HANDLE thread;

    if (!app->mirror_peer[0]) {
        zi_copy_cap(app->notice, 192, L"Link a main server and a mirror first.");
        return;
    }
    InterlockedExchange(&g_mirror_stop, 0);
    thread = CreateThread(NULL, 0, zi_mirror_thread, app, 0, NULL);
    if (thread) {
        CloseHandle(thread);
        zi_copy_cap(app->notice, 192, L"Mirroring started. It copies one file at a time.");
    }
}

int zi_servers_rescan_page(ZiApp *app) {
    char *body;
    char prefix[ZI19_PATH];
    DWORD status = 0;
    char *out = NULL;
    int i;
    size_t used;
    wchar_t rel[ZI19_PATH];

    if (!app || !app->source_server) {
        return 0;
    }
    if (!zi_relative(app->library_root, app->file_dir, rel, ZI19_PATH)) {
        zi_copy_cap(rel, ZI19_PATH, L"Photos");
    }
    WideCharToMultiByte(CP_UTF8, 0, rel, -1, prefix, sizeof prefix, NULL, NULL);
    body = (char *)malloc(256 * 1024);
    if (!body) {
        return 0;
    }
    used = (size_t)sprintf_s(body, 256 * 1024, "{\"prefix\":\"%s\",\"paths\":[", prefix);
    for (i = 0; i < app->file_count && i < 2000; i++) {
        char path[ZI19_PATH];
        wchar_t file_rel[ZI19_PATH];

        if (!zi_relative(app->library_root, app->files[i].path, file_rel, ZI19_PATH)) {
            continue;
        }
        WideCharToMultiByte(CP_UTF8, 0, file_rel, -1, path, sizeof path, NULL, NULL);
        used += (size_t)sprintf_s(body + used, 256 * 1024 - used, "%s\"%s\"", i == 0 ? "" : ",", path);
    }
    strcat_s(body, 256 * 1024, "]}");
    zi_helper_call(L"POST", L"/v1/folders/rescan-page", body, 120000, &status, &out);
    free(body);
    free(out);
    if (status == 200) {
        zi_copy_cap(app->notice, 192, L"Rescanned the page on screen.");
        return 1;
    }
    if (status == 404 || status == 405 || status == 0) {
        zi_copy_cap(app->notice, 192, L"This helper cannot rescan one page. The folder was not walked.");
        return 0;
    }
    swprintf_s(app->notice, 192, L"Rescan did not finish (HTTP %lu).", status);
    return 0;
}

static void zi_19_unlink_wrap(ZiApp *app);

int zi_servers_command(ZiApp *app, int cmd) {
    if (!app) {
        return 0;
    }
    if (cmd >= ZI_CMD_SERVER0 && cmd < ZI_CMD_SERVER0 + ZI19_MAX_SERVERS) {
        int index = cmd - ZI_CMD_SERVER0;
        if (index < 0 || index >= g_count) {
            return 0;
        }
        g_active = index;
        zi_servers_save();
        zi_servers_apply(app);
        swprintf_s(app->notice, 192, L"Server is %s.", g_rows[index].name);
        return ZI_SERVER_DONE | ZI_SERVER_RELOAD;
    }
    if (cmd >= ZI_CMD_MIRROR0 && cmd < ZI_CMD_MIRROR0 + ZI19_MAX_SERVERS) {
        int mirror = cmd - ZI_CMD_MIRROR0;
        if (mirror == g_active || mirror < 0 || mirror >= g_count) {
            return ZI_SERVER_DONE;
        }
        if (!zi19_link(g_rows, g_count, g_rows[g_active].id, g_rows[mirror].id)) {
            zi_copy_cap(app->notice, 192, L"Those two servers could not be linked.");
            return ZI_SERVER_DONE;
        }
        zi_servers_save();
        zi_servers_apply(app);
        zi_write_role(g_rows[g_active].unc, "");
        zi_write_role(g_rows[mirror].unc, "mirror");
        swprintf_s(app->notice, 192, L"%s is the main server. %s is the mirror.", g_rows[g_active].name,
                   g_rows[mirror].name);
        return ZI_SERVER_DONE | ZI_SERVER_RELOAD;
    }
    switch (cmd) {
    case ZI_CMD_UPDATE_HELPER:
        zi_install_helper(app, g_count > 0 ? g_rows[g_active].unc : app->library_root);
        return ZI_SERVER_DONE;
    case ZI_CMD_UNINSTALL_HELPER:
        zi_uninstall_helper(app, g_count > 0 ? g_rows[g_active].unc : app->library_root);
        return ZI_SERVER_DONE;
    case ZI_CMD_FORGET_SERVER:
        if (g_count > 0) {
            int doomed = g_active;
            int i;
            for (i = doomed; i + 1 < g_count; i++) {
                g_rows[i] = g_rows[i + 1];
            }
            g_count--;
            if (g_active >= g_count) {
                g_active = g_count > 0 ? g_count - 1 : 0;
            }
            zi_servers_save();
            zi_servers_apply(app);
            zi_copy_cap(app->notice, 192, L"Forgot that server on this PC. The photos stay on the server.");
            return ZI_SERVER_DONE | ZI_SERVER_RELOAD;
        }
        return ZI_SERVER_DONE;
    case ZI_CMD_MIRROR_UNLINK:
        zi_19_unlink_wrap(app);
        return ZI_SERVER_DONE | ZI_SERVER_RELOAD;
    case ZI_CMD_MIRROR_START:
        zi_start_mirror(app);
        return ZI_SERVER_DONE;
    default:
        break;
    }
    return 0;
}

static void zi_19_unlink_wrap(ZiApp *app) {
    int i;

    InterlockedExchange(&g_mirror_stop, 1);
    zi19_unlink(g_rows, g_count);
    for (i = 0; i < g_count; i++) {
        wchar_t progress[MAX_PATH];

        zi_write_role(g_rows[i].unc, "");
        zi_progress_path(g_rows[i].unc, progress, MAX_PATH);
        DeleteFileW(progress);
    }
    zi_servers_save();
    zi_servers_apply(app);
    zi_copy_cap(app->notice, 192, L"Unlinked. Both libraries stay where they are.");
}
