/* ZImager on Windows. The Mac app in ../ZImage/ZImager is the reference. */
#include <initguid.h>
#include "chrome.h"
#include "grid.h"
#include "editor.h"
#include "folders.h"
#include "helper.h"
#include "library.h"
#include "servers.h"
#include "media.h"
#include "tone.h"

#include <winnetwk.h>

#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <winver.h>
#include <wincodec.h>
#include <windowsx.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>

static ZiApp g_app;

/* The tree that is not on screen. Disk and Server each keep their own folders. */
static ZiFolder g_kept_folders[ZI_MAX_FOLDERS];
static int g_kept_count;
static int g_kept_selected = -1;
static int g_kept_scroll;
static int g_kept_root_open;
static int g_kept_library;
static int g_kept_is_server;
static int g_tree_kept;

static HFONT zi_make_font(int points, int weight, UINT dpi) {
    LOGFONTW lf;

    ZeroMemory(&lf, sizeof lf);
    lf.lfHeight = -MulDiv(points, (int)dpi, 72);
    lf.lfWeight = weight;
    lf.lfQuality = CLEARTYPE_QUALITY;
    lf.lfCharSet = DEFAULT_CHARSET;
    wcscpy_s(lf.lfFaceName, LF_FACESIZE, L"Segoe UI");
    return CreateFontIndirectW(&lf);
}

static void zi_rebuild_fonts(ZiApp *app) {
    if (app->font) {
        DeleteObject(app->font);
    }
    if (app->font_header) {
        DeleteObject(app->font_header);
    }
    if (app->font_hint) {
        DeleteObject(app->font_hint);
    }
    app->font = zi_make_font(13, FW_NORMAL, app->dpi);
    app->font_header = zi_make_font(15, FW_SEMIBOLD, app->dpi);
    app->font_hint = zi_make_font(11, FW_NORMAL, app->dpi);
}

static void zi_make_brushes(ZiApp *app) {
    app->panel = CreateSolidBrush(ZI_PANEL);
    app->canvas_brush = CreateSolidBrush(ZI_CANVAS);
    app->list_brush = CreateSolidBrush(ZI_LIST);
    app->list_on = CreateSolidBrush(ZI_LIST_ON);
    app->button_brush = CreateSolidBrush(ZI_BUTTON);
    app->select_brush = CreateSolidBrush(ZI_SELECT);
    app->white = CreateSolidBrush(RGB(255, 255, 255));
    app->hair = CreatePen(PS_SOLID, 1, ZI_HAIRLINE);
    app->muted_pen = CreatePen(PS_SOLID, 1, ZI_MUTED);
    app->tool_pen = CreatePen(PS_SOLID, 2, ZI_TOOL);
    app->ink_pen = CreatePen(PS_SOLID, 1, ZI_INK);
}

static void zi_free_gdi(ZiApp *app) {
    if (app->font) DeleteObject(app->font);
    if (app->font_header) DeleteObject(app->font_header);
    if (app->font_hint) DeleteObject(app->font_hint);
    if (app->panel) DeleteObject(app->panel);
    if (app->canvas_brush) DeleteObject(app->canvas_brush);
    if (app->list_brush) DeleteObject(app->list_brush);
    if (app->list_on) DeleteObject(app->list_on);
    if (app->button_brush) DeleteObject(app->button_brush);
    if (app->select_brush) DeleteObject(app->select_brush);
    if (app->white) DeleteObject(app->white);
    if (app->hair) DeleteObject(app->hair);
    if (app->muted_pen) DeleteObject(app->muted_pen);
    if (app->tool_pen) DeleteObject(app->tool_pen);
    if (app->ink_pen) DeleteObject(app->ink_pen);
    app->font = NULL;
    app->font_header = NULL;
    app->font_hint = NULL;
}

void zi_layout_now(ZiApp *app) {
    RECT rc;
    HDC hdc;

    if (!app->hwnd) {
        return;
    }
    hdc = GetDC(app->hwnd);
    GetClientRect(app->hwnd, &rc);
    zi_chrome_layout(app, hdc, &rc);
    ReleaseDC(app->hwnd, hdc);
}

static void zi_redraw(ZiApp *app) {
    zi_grid_load(app);
    zi_editor_sync_details(app);
    if (app->hwnd) {
        InvalidateRect(app->hwnd, NULL, FALSE);
    }
}

static void zi_set_title(ZiApp *app) {
    const wchar_t *base;
    wchar_t title[MAX_PATH];

    if (app->opened[0]) {
        base = wcsrchr(app->opened, L'\\');
        base = (base && base[1]) ? base + 1 : app->opened;
        wcscpy_s(title, MAX_PATH, base);
    } else {
        wcscpy_s(title, MAX_PATH, L"ZImager");
    }
    SetWindowTextW(app->hwnd, title);
}

static void zi_notice(ZiApp *app, const wchar_t *text) {
    wcscpy_s(app->notice, sizeof app->notice / sizeof app->notice[0], text);
    zi_redraw(app);
}

static int g_modal;
static wchar_t g_name_buf[ZI_NAME];
static int g_name_ok;
static HWND g_name_edit;

static LRESULT CALLBACK zi_name_proc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    switch (msg) {
    case WM_CREATE: {
        CREATESTRUCTW *created = (CREATESTRUCTW *)lparam;

        g_name_edit = CreateWindowExW(WS_EX_CLIENTEDGE, L"EDIT", (LPCWSTR)created->lpCreateParams,
                                       WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
                                       12, 12, 320, 24, hwnd, (HMENU)100, created->hInstance, NULL);
        CreateWindowExW(0, L"BUTTON", L"OK", WS_CHILD | WS_VISIBLE | BS_DEFPUSHBUTTON,
                        172, 48, 72, 26, hwnd, (HMENU)IDOK, created->hInstance, NULL);
        CreateWindowExW(0, L"BUTTON", L"Cancel", WS_CHILD | WS_VISIBLE,
                        252, 48, 80, 26, hwnd, (HMENU)IDCANCEL, created->hInstance, NULL);
        if (g_name_edit) {
            SendMessageW(g_name_edit, EM_SETSEL, 0, -1);
            SetFocus(g_name_edit);
        }
        return 0;
    }
    case WM_COMMAND:
        if (LOWORD(wparam) == IDOK) {
            if (g_name_edit) {
                GetWindowTextW(g_name_edit, g_name_buf, ZI_NAME);
            }
            g_name_ok = 1;
            DestroyWindow(hwnd);
            return 0;
        }
        if (LOWORD(wparam) == IDCANCEL) {
            g_name_ok = 0;
            DestroyWindow(hwnd);
            return 0;
        }
        break;
    case WM_CLOSE:
        g_name_ok = 0;
        DestroyWindow(hwnd);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static int zi_ask_name(HWND owner, const wchar_t *title, wchar_t *text, size_t cap) {
    MSG msg;
    HWND dlg;
    RECT rc;
    int saved = g_modal;

    if (!text || cap < 2) {
        return 0;
    }
    wcscpy_s(g_name_buf, ZI_NAME, text);
    g_name_ok = 0;
    GetWindowRect(owner, &rc);
    g_modal = 1;
    EnableWindow(owner, FALSE);
    dlg = CreateWindowExW(WS_EX_DLGMODALFRAME, L"ZImagerName", title,
                           WS_POPUP | WS_CAPTION | WS_SYSMENU,
                           rc.left + 120, rc.top + 140, 360, 130,
                           owner, NULL, GetModuleHandleW(NULL), g_name_buf);
    if (!dlg) {
        EnableWindow(owner, TRUE);
        g_modal = saved;
        return 0;
    }
    ShowWindow(dlg, SW_SHOWNORMAL);
    UpdateWindow(dlg);
    while (IsWindow(dlg)) {
        int got = GetMessageW(&msg, NULL, 0, 0);

        if (got == 0) {
            PostQuitMessage(0);
            break;
        }
        if (got < 0) {
            break;
        }
        if (!IsDialogMessageW(dlg, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    EnableWindow(owner, TRUE);
    SetForegroundWindow(owner);
    g_modal = saved;
    if (!g_name_ok) {
        return 0;
    }
    wcscpy_s(text, cap, g_name_buf);
    return 1;
}

static int zi_ask(ZiApp *app, const wchar_t *text, UINT type) {
    int answer;
    int saved = g_modal;

    g_modal = 1;
    answer = MessageBoxW(app && app->hwnd ? app->hwnd : NULL, text, L"ZImager", type);
    g_modal = saved;
    return answer;
}

static int zi_version_string(const void *block, const wchar_t *name, wchar_t *dest, size_t cap) {
    wchar_t query[96];
    wchar_t *value = NULL;
    UINT len = 0;

    dest[0] = L'\0';
    swprintf_s(query, 96, L"\\StringFileInfo\\040904B0\\%s", name);
    if (!VerQueryValueW(block, query, (void **)&value, &len) || !value || !value[0] || cap < 2) {
        return 0;
    }
    wcsncpy_s(dest, cap, value, _TRUNCATE);
    return 1;
}

/* Help, About ZImager. The numbers come from the running executable. */
static void zi_about(HWND hwnd) {
    wchar_t path[MAX_PATH];
    wchar_t product[64];
    wchar_t file[64];
    wchar_t heading[96];
    wchar_t body[MAX_PATH + 160];
    DWORD unused = 0;
    DWORD bytes;
    void *block;
    int saved = g_modal;
    const wchar_t *arch =
#if defined(_M_ARM64)
        L"ARM64";
#elif defined(_M_X64)
        L"x64";
#else
        L"x86";
#endif

    product[0] = L'\0';
    file[0] = L'\0';
    path[0] = L'\0';
    GetModuleFileNameW(NULL, path, MAX_PATH);
    bytes = path[0] ? GetFileVersionInfoSizeW(path, &unused) : 0;
    block = bytes ? malloc(bytes) : NULL;
    if (block && GetFileVersionInfoW(path, 0, bytes, block)) {
        zi_version_string(block, L"ProductVersion", product, 64);
        zi_version_string(block, L"FileVersion", file, 64);
    }
    free(block);
    if (product[0]) {
        swprintf_s(heading, 96, L"ZImager#%s", product);
    } else {
        wcscpy_s(heading, 96, L"ZImager");
    }
    if (file[0]) {
        swprintf_s(body, MAX_PATH + 160, L"File version %s\n%s\n%s", file, arch, path);
    } else {
        swprintf_s(body, MAX_PATH + 160, L"The version resource could not be read.\n%s\n%s", arch, path);
    }
    g_modal = 1;
    ShellAboutW(hwnd, heading, body, LoadIconW(NULL, IDI_APPLICATION));
    g_modal = saved;
}

static int zi_name_less(const void *a, const void *b) {
    return _wcsicmp(((const ZiFolder *)a)->name, ((const ZiFolder *)b)->name);
}

static void zi_clear_folders(ZiApp *app) {
    app->folder_count = 0;
    app->folder_selected = -1;
    app->folder_scroll = 0;
}

static int zi_is_dir(const wchar_t *path) {
    DWORD attr = GetFileAttributesW(path);

    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) != 0;
}

/* Photos is the tree root on the Mac. A picked Photos folder is used as itself. */
static void zi_photos_dir(const wchar_t *library, wchar_t *dest, size_t cap) {
    size_t n;
    wchar_t nested[MAX_PATH];

    dest[0] = L'\0';
    if (!library || !library[0] || cap == 0) {
        return;
    }
    n = wcslen(library);
    while (n > 0 && (library[n - 1] == L'\\' || library[n - 1] == L'/')) {
        n--;
    }
    if (n >= 6 && _wcsnicmp(library + (n - 6), L"Photos", 6) == 0 &&
        (n == 6 || library[n - 7] == L'\\' || library[n - 7] == L'/')) {
        if (n >= cap) {
            n = cap - 1;
        }
        wcsncpy_s(dest, cap, library, n);
        return;
    }
    if (swprintf_s(nested, MAX_PATH, L"%.*s\\Photos", (int)n, library) > 0 && zi_is_dir(nested)) {
        wcscpy_s(dest, cap, nested);
        return;
    }
    wcsncpy_s(dest, cap, library, n >= cap ? cap - 1 : n);
}

static int zi_append_children(ZiApp *app, const wchar_t *directory, int parent, int depth) {
    wchar_t pattern[MAX_PATH];
    WIN32_FIND_DATAW found;
    HANDLE search;
    int begin;
    int added = 0;
    size_t length;

    length = wcslen(directory);
    if (length == 0 || length + 3 >= MAX_PATH) {
        return -1;
    }
    if (directory[length - 1] == L'\\' || directory[length - 1] == L'/') {
        swprintf_s(pattern, MAX_PATH, L"%s*", directory);
    } else {
        swprintf_s(pattern, MAX_PATH, L"%s\\*", directory);
    }
    search = FindFirstFileW(pattern, &found);
    if (search == INVALID_HANDLE_VALUE) {
        return -1;
    }
    begin = app->folder_count;
    do {
        ZiFolder *row;

        if ((found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0) {
            continue;
        }
        if ((found.dwFileAttributes & (FILE_ATTRIBUTE_HIDDEN | FILE_ATTRIBUTE_REPARSE_POINT)) != 0) {
            continue;
        }
        if (found.cFileName[0] == L'.') {
            continue;
        }
        if (app->folder_count >= ZI_MAX_FOLDERS) {
            wcscpy_s(app->notice, 192, L"The folder list shows the first 400 names.");
            break;
        }
        row = &app->folders[app->folder_count];
        ZeroMemory(row, sizeof *row);
        wcscpy_s(row->name, ZI_NAME, found.cFileName);
        row->depth = depth;
        row->parent = parent;
        app->folder_count++;
        added++;
    } while (FindNextFileW(search, &found));
    FindClose(search);
    if (added > 1) {
        qsort(app->folders + begin, (size_t)added, sizeof app->folders[0], zi_name_less);
    }
    return added;
}

static int zi_node_dir(const ZiApp *app, int index, wchar_t *dest, size_t cap) {
    int chain[40];
    int count = 0;
    int cursor = index;

    if (app->source_server) {
        if (!app->library_scan[0]) {
            return 0;
        }
    } else if (!app->root[0]) {
        return 0;
    }
    while (cursor >= 0 && count < 40) {
        chain[count++] = cursor;
        cursor = app->folders[cursor].parent;
    }
    wcscpy_s(dest, cap, app->source_server ? app->library_scan : app->root);
    while (count > 0) {
        const wchar_t *name = app->folders[chain[--count]].name;

        if (wcslen(dest) + wcslen(name) + 2 >= cap) {
            return 0;
        }
        wcscat_s(dest, cap, L"\\");
        wcscat_s(dest, cap, name);
    }
    return 1;
}

int zi_current_folder(const ZiApp *app, wchar_t *dest, size_t cap) {
    const wchar_t *base = app->source_server ? app->library_scan : app->root;

    if (!base[0]) {
        return 0;
    }
    if (app->folder_selected < 0 || app->folder_selected >= app->folder_count) {
        wcscpy_s(dest, cap, base);
        return 1;
    }
    return zi_node_dir(app, app->folder_selected, dest, cap);
}

static void zi_list_folders(ZiApp *app) {
    zi_clear_folders(app);
    app->folders_are_library = 0;
    app->tree_root_open = 1;
    if (!app->root[0]) {
        app->tree_root_open = 0;
        return;
    }
    if (zi_append_children(app, app->root, -1, 0) < 0) {
        wcscpy_s(app->notice, 192, L"That folder could not be read.");
    }
}

static void zi_list_library(ZiApp *app) {
    wchar_t dir[MAX_PATH];

    zi_photos_dir(app->library_root, dir, MAX_PATH);
    wcscpy_s(app->library_scan, MAX_PATH, dir);
    zi_clear_folders(app);
    app->tree_root_open = 1;
    app->folders_are_library = 1;
    if (!dir[0] || zi_append_children(app, dir, -1, 0) < 0) {
        wcscpy_s(app->notice, 192, L"That folder could not be read.");
    }
}

static void zi_ensure_library_tree(ZiApp *app) {
    wchar_t dir[MAX_PATH];

    if (!app->library_root[0]) {
        return;
    }
    zi_photos_dir(app->library_root, dir, MAX_PATH);
    if (app->folders_are_library && wcscmp(app->library_scan, dir) == 0) {
        return;
    }
    zi_list_library(app);
}

static void zi_expand_folder(ZiApp *app, int index) {
    wchar_t dir[MAX_PATH];
    ZiFolder *row;

    if (index < 0 || index >= app->folder_count) {
        return;
    }
    row = &app->folders[index];
    row->expanded = 1;
    if (row->loaded) {
        return;
    }
    row->loaded = 1;
    if (!zi_node_dir(app, index, dir, MAX_PATH) || zi_append_children(app, dir, index, row->depth + 1) < 0) {
        wcscpy_s(app->notice, 192, L"That folder could not be read.");
    }
}

static int zi_folder_file(wchar_t *path, size_t cap) {
    wchar_t local[MAX_PATH];
    DWORD n;

    if (!path || cap < 16) {
        return 0;
    }
    n = GetEnvironmentVariableW(L"LOCALAPPDATA", local, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) {
        return 0;
    }
    if (swprintf_s(path, cap, L"%ls\\ZImageWin", local) < 0) {
        return 0;
    }
    CreateDirectoryW(path, NULL);
    if (swprintf_s(path, cap, L"%ls\\ZImageWin\\folder.ini", local) < 0) {
        return 0;
    }
    return 1;
}

static void zi_trim_dir(wchar_t *path) {
    size_t n;

    if (!path) {
        return;
    }
    n = wcslen(path);
    while (n > 1 && (path[n - 1] == L'\\' || path[n - 1] == L'/')) {
        if (n == 3 && path[1] == L':') {
            break;
        }
        path[--n] = L'\0';
    }
}

static int zi_chain_dir(const wchar_t *root, const ZiFolder *folders, int count, int index,
                        wchar_t *dest, size_t cap) {
    int chain[40];
    int links = 0;
    int cursor = index;

    if (!root || !root[0] || !dest || cap == 0) {
        return 0;
    }
    if (!folders || index < 0 || index >= count) {
        wcscpy_s(dest, cap, root);
        return 1;
    }
    while (cursor >= 0 && cursor < count && links < 40) {
        chain[links++] = cursor;
        cursor = folders[cursor].parent;
    }
    wcscpy_s(dest, cap, root);
    while (links > 0) {
        const wchar_t *name = folders[chain[--links]].name;

        if (wcslen(dest) + wcslen(name) + 2 >= cap) {
            wcscpy_s(dest, cap, root);
            return 1;
        }
        wcscat_s(dest, cap, L"\\");
        wcscat_s(dest, cap, name);
    }
    return 1;
}

static int zi_find_child(const ZiApp *app, int parent, const wchar_t *name) {
    int i;

    for (i = 0; i < app->folder_count; i++) {
        if (app->folders[i].parent == parent && _wcsicmp(app->folders[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static void zi_reveal_selection(ZiApp *app) {
    int visible[ZI_MAX_FOLDERS];
    int shown = 0;
    int stack_parent[40];
    int stack_index[40];
    int depth = 0;
    int i;

    app->folder_scroll = 0;
    if (app->folder_selected < 0 || !app->tree_root_open) {
        return;
    }
    stack_parent[0] = -1;
    stack_index[0] = 0;
    depth = 1;
    while (depth > 0) {
        int parent = stack_parent[depth - 1];
        int index = stack_index[depth - 1];
        int found = 0;

        for (i = index; i < app->folder_count; i++) {
            if (app->folders[i].parent != parent) {
                continue;
            }
            if (parent < 0 && !app->tree_root_open) {
                continue;
            }
            if (shown >= ZI_MAX_FOLDERS) {
                return;
            }
            visible[shown++] = i;
            stack_index[depth - 1] = i + 1;
            found = 1;
            if (i == app->folder_selected) {
                app->folder_scroll = shown - 1;
                return;
            }
            if (app->folders[i].expanded && depth < 40 && shown < ZI_MAX_FOLDERS) {
                stack_parent[depth] = i;
                stack_index[depth] = 0;
                depth++;
            }
            break;
        }
        if (!found) {
            depth--;
        }
        if (shown >= ZI_MAX_FOLDERS) {
            return;
        }
    }
}

/* Opens each ancestor of the saved folder so that row is selected in the tree. */
static void zi_select_saved(ZiApp *app, const wchar_t *selection) {
    wchar_t rest[MAX_PATH];
    wchar_t *cursor;
    size_t root_len;
    int parent = -1;

    app->folder_selected = -1;
    app->tree_root_open = 1;
    if (!selection || !selection[0] || !app->root[0]) {
        return;
    }
    root_len = wcslen(app->root);
    if (_wcsicmp(selection, app->root) == 0) {
        return;
    }
    if (wcslen(selection) <= root_len || _wcsnicmp(selection, app->root, root_len) != 0) {
        return;
    }
    if (selection[root_len] != L'\\' && selection[root_len] != L'/') {
        return;
    }
    wcscpy_s(rest, MAX_PATH, selection + root_len + 1);
    cursor = rest;
    while (cursor[0]) {
        wchar_t *slash = wcschr(cursor, L'\\');
        int found;

        if (!slash) {
            slash = wcschr(cursor, L'/');
        }
        if (slash) {
            *slash = L'\0';
        }
        if (!cursor[0]) {
            break;
        }
        if (parent >= 0) {
            zi_expand_folder(app, parent);
        }
        found = zi_find_child(app, parent, cursor);
        if (found < 0) {
            app->folder_selected = parent;
            return;
        }
        parent = found;
        cursor = slash ? slash + 1 : cursor + wcslen(cursor);
    }
    app->folder_selected = parent;
    if (parent >= 0) {
        zi_expand_folder(app, parent);
    }
}

static void zi_remember_disk(ZiApp *app) {
    wchar_t path[MAX_PATH];
    wchar_t selection[MAX_PATH];
    const ZiFolder *folders;
    int count;
    int selected;
    FILE *file;

    if (!app->root[0] || !zi_is_dir(app->root) || !zi_folder_file(path, MAX_PATH)) {
        return;
    }
    if (!app->source_server) {
        folders = app->folders;
        count = app->folder_count;
        selected = app->folder_selected;
    } else if (g_tree_kept && !g_kept_is_server) {
        folders = g_kept_folders;
        count = g_kept_count;
        selected = g_kept_selected;
    } else {
        folders = NULL;
        count = 0;
        selected = -1;
    }
    if (!zi_chain_dir(app->root, folders, count, selected, selection, MAX_PATH)) {
        return;
    }
    if (_wfopen_s(&file, path, L"wt, ccs=UTF-8") != 0 || !file) {
        return;
    }
    fwprintf(file, L"root=%ls\nselection=%ls\n", app->root, selection);
    fclose(file);
}

static void zi_restore_disk_folder(ZiApp *app) {
    wchar_t path[MAX_PATH];
    wchar_t root[MAX_PATH];
    wchar_t selection[MAX_PATH];
    wchar_t line[MAX_PATH + 32];
    FILE *file;

    root[0] = L'\0';
    selection[0] = L'\0';
    if (!zi_folder_file(path, MAX_PATH)) {
        return;
    }
    if (_wfopen_s(&file, path, L"rt, ccs=UTF-8") != 0 || !file) {
        return;
    }
    while (fgetws(line, (int)(sizeof line / sizeof line[0]), file)) {
        size_t n = wcslen(line);

        while (n > 0 && (line[n - 1] == L'\n' || line[n - 1] == L'\r')) {
            line[--n] = L'\0';
        }
        if (wcsncmp(line, L"root=", 5) == 0 && wcslen(line + 5) < MAX_PATH) {
            wcscpy_s(root, MAX_PATH, line + 5);
        } else if (wcsncmp(line, L"selection=", 10) == 0 && wcslen(line + 10) < MAX_PATH) {
            wcscpy_s(selection, MAX_PATH, line + 10);
        }
    }
    fclose(file);
    zi_trim_dir(root);
    zi_trim_dir(selection);
    if (!root[0]) {
        return;
    }
    if (!zi_is_dir(root)) {
        wcscpy_s(app->notice, 192, L"The last folder could not be opened.");
        app->disk_folder = 1;
        zi_redraw(app);
        return;
    }
    wcscpy_s(app->root, MAX_PATH, root);
    app->source_server = 0;
    app->disk_folder = 1;
    app->notice[0] = L'\0';
    zi_list_folders(app);
    if (!zi_is_dir(selection)) {
        selection[0] = L'\0';
    }
    zi_select_saved(app, selection);
    zi_reveal_selection(app);
    zi_redraw(app);
}

int zi_folder_has_chevron(const ZiApp *app, int index) {
    int i;

    if (index < 0) {
        for (i = 0; i < app->folder_count; i++) {
            if (app->folders[i].parent < 0) {
                return 1;
            }
        }
        return 0;
    }
    if (index >= app->folder_count) {
        return 0;
    }
    if (!app->folders[index].loaded) {
        return 1;
    }
    for (i = 0; i < app->folder_count; i++) {
        if (app->folders[i].parent == index) {
            return 1;
        }
    }
    return 0;
}

static int zi_pick(HWND owner, wchar_t *dest, size_t cap, const wchar_t *title, int folder) {
    IFileOpenDialog *dlg = NULL;
    IShellItem *item = NULL;
    PWSTR path = NULL;
    DWORD options = 0;
    HRESULT hr;
    int ok = 0;
    static const COMDLG_FILTERSPEC k_types[] = {
        { L"Photographs", L"*.jpg;*.jpeg;*.png;*.tif;*.tiff;*.heic;*.heif;*.webp;*.gif;*.bmp;*.dng;*.raf;*.arw;*.cr2;*.nef;*.orf;*.rw2;*.raw;*.x3f;*.pdf;*.zimg" },
        { L"All files", L"*.*" }
    };

    hr = CoCreateInstance(&CLSID_FileOpenDialog, NULL, CLSCTX_INPROC_SERVER, &IID_IFileOpenDialog, (void **)&dlg);
    if (FAILED(hr) || !dlg) {
        return 0;
    }
    dlg->lpVtbl->GetOptions(dlg, &options);
    options |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST;
    options |= folder ? FOS_PICKFOLDERS : FOS_FILEMUSTEXIST;
    dlg->lpVtbl->SetOptions(dlg, options);
    dlg->lpVtbl->SetTitle(dlg, title);
    if (!folder) {
        dlg->lpVtbl->SetFileTypes(dlg, 2, k_types);
    }
    hr = dlg->lpVtbl->Show(dlg, owner);
    if (SUCCEEDED(hr)) {
        hr = dlg->lpVtbl->GetResult(dlg, &item);
    }
    if (SUCCEEDED(hr) && item) {
        hr = item->lpVtbl->GetDisplayName(item, SIGDN_FILESYSPATH, &path);
    }
    if (SUCCEEDED(hr) && path && wcslen(path) < cap) {
        wcscpy_s(dest, cap, path);
        ok = 1;
    }
    if (path) {
        CoTaskMemFree(path);
    }
    if (item) {
        item->lpVtbl->Release(item);
    }
    dlg->lpVtbl->Release(dlg);
    return ok;
}

static void zi_swap_tree(ZiApp *app) {
    int i;
    int swap;
    ZiFolder row;

    for (i = 0; i < ZI_MAX_FOLDERS; i++) {
        row = app->folders[i];
        app->folders[i] = g_kept_folders[i];
        g_kept_folders[i] = row;
    }
    swap = app->folder_count;
    app->folder_count = g_kept_count;
    g_kept_count = swap;
    swap = app->folder_selected;
    app->folder_selected = g_kept_selected;
    g_kept_selected = swap;
    swap = app->folder_scroll;
    app->folder_scroll = g_kept_scroll;
    g_kept_scroll = swap;
    swap = app->tree_root_open;
    app->tree_root_open = g_kept_root_open;
    g_kept_root_open = swap;
    swap = app->folders_are_library;
    app->folders_are_library = g_kept_library;
    g_kept_library = swap;
    g_kept_is_server = !g_kept_is_server;
}

static void zi_store_tree(ZiApp *app, int server) {
    memcpy(g_kept_folders, app->folders, sizeof g_kept_folders);
    g_kept_count = app->folder_count;
    g_kept_selected = app->folder_selected;
    g_kept_scroll = app->folder_scroll;
    g_kept_root_open = app->tree_root_open;
    g_kept_library = app->folders_are_library;
    g_kept_is_server = server;
    g_tree_kept = 1;
}

/* Shows Disk or Server and brings that side's folder tree back. */
static void zi_show_source(ZiApp *app, int server) {
    if (app->source_server == server) {
        if (server) {
            zi_ensure_library_tree(app);
        }
        return;
    }
    if (g_tree_kept && g_kept_is_server == server) {
        zi_swap_tree(app);
    } else {
        zi_store_tree(app, app->source_server);
        zi_clear_folders(app);
        app->tree_root_open = 0;
        app->folders_are_library = 0;
    }
    app->source_server = server;
    if (server) {
        zi_ensure_library_tree(app);
    }
}

static int zi_path_is_zimg(const wchar_t *path) {
    const wchar_t *dot = wcsrchr(path, L'.');

    return dot && _wcsicmp(dot, L".zimg") == 0;
}

static void zi_open_file(ZiApp *app) {
    wchar_t path[MAX_PATH];

    path[0] = L'\0';
    app->notice[0] = L'\0';
    if (!zi_pick(app->hwnd, path, MAX_PATH, L"Open File", 0)) {
        return;
    }
    if (zi_path_is_zimg(path)) {
        zi_editor_open_zimg(app, path);
        return;
    }
    zi_show_source(app, 0);
    zi_editor_open_path(app, path);
}

static void zi_open_folder(ZiApp *app) {
    wchar_t path[MAX_PATH];

    path[0] = L'\0';
    app->notice[0] = L'\0';
    if (!zi_pick(app->hwnd, path, MAX_PATH, L"Open Folder", 1)) {
        return;
    }
    zi_show_source(app, 0);
    wcscpy_s(app->root, MAX_PATH, path);
    app->disk_folder = 1;
    zi_list_folders(app);
    zi_remember_disk(app);
    zi_set_title(app);
    zi_redraw(app);
}

static const wchar_t k_library_unc[] = L"\\\\192.168.1.147\\BackupData\\PhotoVideoAudio";

static int zi_adopt_share(ZiApp *app) {
    DWORD attr;

    if (app->library_root[0]) {
        return 1;
    }
    attr = GetFileAttributesW(k_library_unc);
    if (attr == INVALID_FILE_ATTRIBUTES || (attr & FILE_ATTRIBUTE_DIRECTORY) == 0) {
        return 0;
    }
    wcscpy_s(app->library_root, MAX_PATH, k_library_unc);
    return 1;
}

static void zi_prompt_share(ZiApp *app) {
    NETRESOURCEW resource;

    if (zi_adopt_share(app)) {
        return;
    }
    ZeroMemory(&resource, sizeof resource);
    resource.dwType = RESOURCETYPE_DISK;
    resource.lpRemoteName = L"\\\\192.168.1.147\\BackupData";
    WNetAddConnection3W(app->hwnd, &resource, NULL, NULL, CONNECT_INTERACTIVE | CONNECT_PROMPT);
    zi_adopt_share(app);
}

static void zi_watch_server(ZiApp *app) {
    if (!app->hwnd) {
        return;
    }
    if (app->source_server) {
        SetTimer(app->hwnd, 1, 10000, NULL);
        zi_helper_refresh(app->hwnd);
        zi_library_refresh_pass(app);
    } else {
        KillTimer(app->hwnd, 1);
        zi_library_clear_pass(app);
    }
}

static void zi_choose_library(ZiApp *app) {
    app->notice[0] = L'\0';
    if (!zi_pick(app->hwnd, app->library_root, MAX_PATH, L"Choose Library Base Folder", 1)) {
        return;
    }
    zi_show_source(app, 1);
    app->server_folder = 1;
    app->library_section = 0;
    zi_list_library(app);
    zi_watch_server(app);
    zi_redraw(app);
}

static void zi_show_folder(ZiApp *app) {
    app->notice[0] = L'\0';
    if (app->source_server) {
        app->server_folder = 1;
    } else {
        app->disk_folder = 1;
    }
    zi_editor_match_folder_tile(app);
    zi_editor_use_zoom(app);
    zi_redraw(app);
}

static void zi_show_image(ZiApp *app) {
    app->notice[0] = L'\0';
    if (app->file_selected >= 0 && app->file_selected < app->file_count &&
        !app->files[app->file_selected].video) {
        zi_editor_open_selection(app);
        return;
    }
    if (app->source_server) {
        app->server_folder = 0;
    } else {
        app->disk_folder = 0;
    }
    zi_redraw(app);
}

static void zi_sync_menu(ZiApp *app, HMENU menu) {
    HMENU file = GetSubMenu(menu, 0);
    HMENU edit = GetSubMenu(menu, 1);
    HMENU view = GetSubMenu(menu, 2);
    int folder;
    UINT save_on;

    if (file) {
        save_on = app->photo_path[0] && !zi_servers_blocks_edit(app) ? MF_ENABLED : MF_GRAYED;
        EnableMenuItem(file, ZI_CMD_SAVE, MF_BYCOMMAND | save_on);
        EnableMenuItem(file, ZI_CMD_SAVE_AS, MF_BYCOMMAND | save_on);
    }
    if (!edit || !view) {
        return;
    }
    EnableMenuItem(edit, ZI_CMD_UNDO, MF_BYCOMMAND | (zi_editor_can_undo(app) && !zi_servers_blocks_edit(app) ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(edit, ZI_CMD_REDO, MF_BYCOMMAND | (zi_editor_can_redo(app) && !zi_servers_blocks_edit(app) ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(edit, ZI_CMD_COPY, MF_BYCOMMAND | (zi_editor_can_copy(app) ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(edit, ZI_CMD_PASTE, MF_BYCOMMAND | (zi_editor_can_paste(app) && !zi_servers_blocks_edit(app) ? MF_ENABLED : MF_GRAYED));
    folder = zi_showing_folder(app);
    CheckMenuItem(view, ZI_CMD_FOLDER_VIEW, MF_BYCOMMAND | (folder ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(view, ZI_CMD_IMAGE_VIEW, MF_BYCOMMAND | (folder ? MF_UNCHECKED : MF_CHECKED));
    CheckMenuItem(view, ZI_CMD_DISK, MF_BYCOMMAND | (app->source_server ? MF_UNCHECKED : MF_CHECKED));
    CheckMenuItem(view, ZI_CMD_SERVER, MF_BYCOMMAND | (app->source_server ? MF_CHECKED : MF_UNCHECKED));
    CheckMenuItem(view, ZI_CMD_SUBFOLDER, MF_BYCOMMAND | (app->subfolders ? MF_CHECKED : MF_UNCHECKED));
    EnableMenuItem(view, ZI_CMD_ROT_LEFT, MF_BYCOMMAND | (zi_editor_can_rotate(app) ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(view, ZI_CMD_ROT_RIGHT, MF_BYCOMMAND | (zi_editor_can_rotate(app) ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(view, ZI_CMD_FLIP_H, MF_BYCOMMAND | (zi_editor_can_rotate(app) ? MF_ENABLED : MF_GRAYED));
    EnableMenuItem(view, ZI_CMD_FLIP_V, MF_BYCOMMAND | (zi_editor_can_rotate(app) ? MF_ENABLED : MF_GRAYED));
}

static void zi_server_follow(ZiApp *app, int flags) {
    if (flags & ZI_SERVER_RELOAD) {
        app->server_folder = 1;
        app->library_section = 0;
        zi_show_source(app, 1);
        zi_list_library(app);
        zi_watch_server(app);
    }
    zi_redraw(app);
}

static void zi_add_server(ZiApp *app) {
    wchar_t unc[MAX_PATH];
    wchar_t host[64];
    wchar_t name[96];
    const wchar_t *leaf;

    unc[0] = L'\0';
    if (!zi_pick(app->hwnd, unc, MAX_PATH, L"Add Server", 1) || !unc[0]) {
        return;
    }
    leaf = wcsrchr(unc, L'\\');
    leaf = (leaf && leaf[1]) ? leaf + 1 : L"Server";
    wcscpy_s(name, 96, leaf);
    wcscpy_s(host, 64, app->helper_host[0] ? app->helper_host : ZI_HELPER_HOST);
    if (!zi_ask_name(app->hwnd, L"Helper address", host, 64)) {
        return;
    }
    zi_server_follow(app, zi_servers_add(app, unc, name, host));
}

static HMENU zi_popup_menu(const ZiApp *app) {
    HMENU menu = CreatePopupMenu();

    if (app->source_server) {
        zi_servers_menu(app, menu);
        AppendMenuW(menu, MF_STRING, ZI_CMD_CHOOSE_LIBRARY, L"Choose Library Base Folder");
        AppendMenuW(menu, MF_STRING, ZI_CMD_PAIR, L"Pair with Helper");
    } else {
        AppendMenuW(menu, MF_STRING, ZI_CMD_OPEN_FILE, L"Open File");
        AppendMenuW(menu, MF_STRING, ZI_CMD_OPEN_FOLDER, L"Open Folder");
    }
    return menu;
}

static void zi_show_popup(ZiApp *app) {
    HMENU menu;
    RECT rc;
    int i;
    int found = 0;

    zi_layout_now(app);
    for (i = 0; i < app->ctrl_count; i++) {
        if (app->ctrls[i].id == ZI_ID_MENU) {
            rc = app->ctrls[i].rc;
            found = 1;
            break;
        }
    }
    if (!found) {
        return;
    }
    menu = zi_popup_menu(app);
    ClientToScreen(app->hwnd, (POINT *)&rc.left);
    ClientToScreen(app->hwnd, (POINT *)&rc.right);
    TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN, rc.left, rc.bottom, 0, app->hwnd, NULL);
    DestroyMenu(menu);
}

static int zi_chevron_hit(const ZiApp *app, int extra, int x) {
    int depth = extra < 0 ? 0 : app->folders[extra].depth + 1;
    int left = app->regions.sidebar.left + zi_px(app, 8) + zi_px(app, 14) * depth;
    int right = left + zi_px(app, 16);

    return x >= left && x < right;
}

static void zi_on_tree_click(ZiApp *app, int extra, int x) {
    int chevron = zi_folder_has_chevron(app, extra) && zi_chevron_hit(app, extra, x);

    app->notice[0] = L'\0';
    if (extra < 0) {
        if (chevron) {
            app->tree_root_open = !app->tree_root_open;
        } else {
            app->folder_selected = -1;
            app->tree_root_open = 1;
            if (app->source_server) {
                zi_library_show_photos(app);
                app->server_folder = 1;
            } else {
                app->disk_folder = 1;
            }
        }
        if (!app->source_server) {
            zi_remember_disk(app);
        }
        zi_redraw(app);
        return;
    }
    if (chevron && app->folders[extra].expanded) {
        app->folders[extra].expanded = 0;
    } else if (chevron) {
        zi_expand_folder(app, extra);
    } else {
        app->folder_selected = extra;
        if (app->source_server) {
            zi_library_show_photos(app);
            app->server_folder = 1;
        } else {
            app->disk_folder = 1;
        }
        if (!app->folders[extra].expanded) {
            zi_expand_folder(app, extra);
        }
    }
    if (!app->source_server) {
        zi_remember_disk(app);
    }
    zi_redraw(app);
}

static void zi_pick_skin_preset(ZiApp *app) {
    HMENU menu;
    POINT pt;
    RECT rc = { 0 };
    int i;
    int cmd;
    int found = 0;

    if (!app->hwnd) {
        return;
    }
    for (i = 0; i < app->ctrl_count; i++) {
        if (app->ctrls[i].id == ZI_ID_SKIN_MENU) {
            rc = app->ctrls[i].rc;
            found = 1;
            break;
        }
    }
    if (!found) {
        return;
    }
    pt.x = rc.left;
    pt.y = rc.bottom;
    ClientToScreen(app->hwnd, &pt);
    menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    for (i = 0; i < zi_skin_count(); i++) {
        UINT flags = MF_STRING;

        if (i == app->skin_preset) {
            flags |= MF_CHECKED;
        }
        AppendMenuW(menu, flags, (UINT_PTR)(i + 1), zi_skin_label(i));
    }
    SetForegroundWindow(app->hwnd);
    cmd = (int)TrackPopupMenu(menu,
                              TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN,
                              pt.x, pt.y, 0, app->hwnd, NULL);
    DestroyMenu(menu);
    if (cmd >= 1 && cmd <= zi_skin_count()) {
        app->skin_preset = cmd - 1;
        zi_redraw(app);
    }
}

static void zi_pick_lens(ZiApp *app) {
    HMENU menu;
    POINT pt;
    RECT rc = { 0 };
    int i;
    int cmd;
    int found = 0;
    int current = app->edit.lens;

    if (!app->hwnd || !app->photo_path[0] || app->photo_failed) {
        return;
    }
    for (i = 0; i < app->ctrl_count; i++) {
        if (app->ctrls[i].id == ZI_ID_LENS_MENU) {
            rc = app->ctrls[i].rc;
            found = 1;
            break;
        }
    }
    if (!found) {
        return;
    }
    if (current < 0 || current >= zi_lens_count()) {
        current = 0;
    }
    pt.x = rc.left;
    pt.y = rc.bottom;
    ClientToScreen(app->hwnd, &pt);
    menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    for (i = 0; i < zi_lens_count(); i++) {
        UINT flags = MF_STRING;

        if (i == current) {
            flags |= MF_CHECKED;
        }
        AppendMenuW(menu, flags, (UINT_PTR)(i + 1), zi_lens_label(i));
    }
    SetForegroundWindow(app->hwnd);
    cmd = (int)TrackPopupMenu(menu,
                              TPM_RETURNCMD | TPM_NONOTIFY | TPM_LEFTALIGN | TPM_TOPALIGN,
                              pt.x, pt.y, 0, app->hwnd, NULL);
    DestroyMenu(menu);
    if (cmd >= 1 && cmd <= zi_lens_count()) {
        zi_editor_choose_lens(app, cmd - 1);
    }
}

static void zi_on_click(ZiApp *app, int id, int extra, int x) {
    POINT pt;

    switch (id) {
    case ZI_ID_MENU:
        zi_show_popup(app);
        break;
    case ZI_ID_OPEN_FILE:
        zi_open_file(app);
        break;
    case ZI_ID_OPEN_FOLDER:
        zi_open_folder(app);
        break;
    case ZI_ID_SOURCE_DISK:
        app->notice[0] = L'\0';
        zi_show_source(app, 0);
        zi_watch_server(app);
        zi_redraw(app);
        break;
    case ZI_ID_SOURCE_SERVER:
        app->notice[0] = L'\0';
        zi_show_source(app, 1);
        zi_watch_server(app);
        zi_redraw(app);
        break;
    case ZI_ID_SUBFOLDER:
        app->subfolders = !app->subfolders;
        zi_redraw(app);
        break;
    case ZI_ID_VIEW_FOLDER:
        zi_show_folder(app);
        break;
    case ZI_ID_VIEW_IMAGE:
        zi_show_image(app);
        break;
    case ZI_ID_UNDO:
        zi_editor_undo(app);
        break;
    case ZI_ID_REDO:
        zi_editor_redo(app);
        break;
    case ZI_ID_COPY:
        zi_editor_copy(app);
        break;
    case ZI_ID_PASTE:
    case ZI_ID_FOLDER_PASTE:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not take edits.");
            break;
        }
        zi_editor_paste(app);
        break;
    case ZI_ID_ROT_LEFT:
        zi_editor_rotate(app, 0);
        break;
    case ZI_ID_ROT_RIGHT:
        zi_editor_rotate(app, 1);
        break;
    case ZI_ID_FOLDER_EXPORT:
    case ZI_ID_EXPORT:
        zi_editor_export(app);
        break;
    case ZI_ID_FOLDER_PRINT:
    case ZI_ID_PRINT:
        zi_editor_print(app);
        break;
    case ZI_ID_SELECT:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not take edits.");
            break;
        }
        zi_editor_toggle_select(app);
        break;
    case ZI_ID_CROP:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not take edits.");
            break;
        }
        zi_editor_apply_crop(app);
        break;
    case ZI_ID_DUST:
        zi_editor_touch_dust(app);
        break;
    case ZI_ID_SCRATCHES:
        zi_editor_touch_scratches(app);
        break;
    case ZI_ID_SPOT:
        zi_editor_toggle_spot(app);
        break;
    case ZI_ID_SCRATCH:
        zi_editor_toggle_scratch(app);
        break;
    case ZI_ID_ZOOM:
        zi_editor_use_zoom(app);
        break;
    case ZI_ID_LIB:
        zi_library_open_section(app, extra);
        zi_redraw(app);
        break;
    case ZI_ID_EVENTS:
        zi_library_toggle_events(app);
        zi_redraw(app);
        break;
    case ZI_ID_REORG:
        zi_library_toggle_reorg(app);
        zi_redraw(app);
        break;
    case ZI_ID_TREE:
        zi_on_tree_click(app, extra, x);
        break;
    case ZI_ID_SECTION:
        if (extra >= 0 && extra < ZI_SECTIONS) {
            app->section_open[extra] = !app->section_open[extra];
            zi_redraw(app);
        }
        break;
    case ZI_ID_HISTORY:
        zi_editor_history_select(app, extra);
        break;
    case ZI_ID_AUTO:
        zi_editor_auto(app);
        break;
    case ZI_ID_RESET:
        zi_editor_reset(app);
        break;
    case ZI_ID_COLOR_WHITE:
        app->eyedropper_skin = 0;
        zi_redraw(app);
        break;
    case ZI_ID_COLOR_SKIN:
        app->eyedropper_skin = 1;
        zi_redraw(app);
        break;
    case ZI_ID_EYEDROPPER:
        zi_editor_toggle_eyedropper(app);
        break;
    case ZI_ID_HORIZON:
        zi_editor_toggle_horizon(app);
        break;
    case ZI_ID_CORNER_PIN:
        zi_editor_set_corner_pin(app, !app->edit.has_corners);
        break;
    case ZI_ID_LENS_MENU:
        zi_pick_lens(app);
        break;
    case ZI_ID_SKIN_MENU:
        zi_pick_skin_preset(app);
        break;
    case ZI_ID_SWATCH:
        if (extra >= 0 && extra < zi_skin_count()) {
            app->skin_preset = extra;
            zi_redraw(app);
        }
        break;
    case ZI_ID_SPLIT:
        app->drag_split = 1;
        app->drag_anchor_width = app->source_server ? app->library_width : app->tree_width;
        GetCursorPos(&pt);
        app->drag_anchor_x = pt.x;
        SetCapture(app->hwnd);
        break;
    case ZI_ID_FLATTEN:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not take edits.");
            break;
        }
        zi_editor_flatten(app);
        break;
    case ZI_ID_REDEYE:
        zi_editor_redeye_toggle(app);
        break;
    case ZI_ID_CURVE_RGB:
        zi_editor_curve_channel(app, 0);
        break;
    case ZI_ID_CURVE_RED:
        zi_editor_curve_channel(app, 1);
        break;
    case ZI_ID_CURVE_GREEN:
        zi_editor_curve_channel(app, 2);
        break;
    case ZI_ID_CURVE_BLUE:
        zi_editor_curve_channel(app, 3);
        break;
    case ZI_ID_CURVE_LINEAR:
        zi_editor_curve_preset(app, 0);
        break;
    case ZI_ID_CURVE_MATTE:
        zi_editor_curve_preset(app, 1);
        break;
    case ZI_ID_CURVE_MOODY:
        zi_editor_curve_preset(app, 2);
        break;
    case ZI_ID_CURVE_PUNCH:
        zi_editor_curve_preset(app, 3);
        break;
    case ZI_ID_CURVE_LOFI:
        zi_editor_curve_preset(app, 4);
        break;
    case ZI_ID_FIND: {
        wchar_t text[ZI_NAME];

        zi_library_read_filter(text, ZI_NAME);
        zi_grid_set_filter(app, text);
        break;
    }
    case ZI_ID_CLEAR_FILTER:
        zi_library_set_filter_text(L"");
        zi_grid_set_filter(app, L"");
        break;
    case ZI_ID_PAGE_FIRST:
        zi_grid_set_page(app, 0);
        break;
    case ZI_ID_PAGE_PREV:
        zi_grid_set_page(app, app->file_page - 1);
        break;
    case ZI_ID_PAGE_NEXT:
        zi_grid_set_page(app, app->file_page + 1);
        break;
    case ZI_ID_PAGE_LAST:
        zi_grid_set_page(app, zi_grid_page_count(app) - 1);
        break;
    case ZI_ID_FOLD_PREVIEW:
        app->fold_preview = !app->fold_preview;
        zi_redraw(app);
        break;
    case ZI_ID_FOLD_PAGE:
        app->fold_page = !app->fold_page;
        zi_redraw(app);
        break;
    case ZI_ID_FOLD_DATE:
        app->fold_date = !app->fold_date;
        zi_redraw(app);
        break;
    case ZI_ID_FOLD_MOVE:
        app->fold_move = !app->fold_move;
        zi_redraw(app);
        break;
    case ZI_ID_FOLD_MERGE:
        app->fold_merge = !app->fold_merge;
        zi_redraw(app);
        break;
    case ZI_ID_FOLD_BUILD:
        app->fold_build = !app->fold_build;
        zi_redraw(app);
        break;
    case ZI_ID_MOVE_NAME: {
        wchar_t text[ZI_NAME];

        wcscpy_s(text, ZI_NAME, app->move_name);
        if (zi_ask_name(app->hwnd, L"Folder", text, ZI_NAME)) {
            wcscpy_s(app->move_name, ZI_NAME, text);
            zi_redraw(app);
        }
        break;
    }
    case ZI_ID_MOVE_SUB:
        app->move_sub = !app->move_sub;
        zi_redraw(app);
        break;
    case ZI_ID_SET_DATE:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not change dates.");
            break;
        }
        zi_library_apply_date(app);
        break;
    case ZI_ID_MOVE_GO:
        zi_library_read_move(app);
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not move photos.");
            break;
        }
        if (zi_disk_move_marked(app, app->move_name, app->move_sub)) {
            if (app->move_sub && app->folder_selected >= 0 && app->folder_selected < app->folder_count) {
                app->folders[app->folder_selected].loaded = 0;
                zi_expand_folder(app, app->folder_selected);
            } else {
                zi_list_folders(app);
            }
            zi_redraw(app);
        }
        break;
    case ZI_ID_ORGANIZE:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not organize photos.");
            break;
        }
        if (zi_ask(app, L"Organize the photos on this page into year and day folders?",
                   MB_YESNO | MB_ICONQUESTION) == IDYES) {
            zi_disk_organize(app);
        }
        break;
    case ZI_ID_CLEAN_DATE: {
        wchar_t dir[MAX_PATH];

        if (!zi_current_folder(app, dir, MAX_PATH)) {
            break;
        }
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not clean folders.");
            break;
        }
        if (zi_ask(app, L"Delete empty folders and junk files in this folder?",
                   MB_YESNO | MB_ICONQUESTION) == IDYES) {
            zi_clean_junk(dir, 1);
        }
        break;
    }
    case ZI_ID_RESCAN:
        zi_servers_rescan_page(app);
        zi_redraw(app);
        break;
    case ZI_ID_BUILD_PREV:
        zi_grid_build_previews(app);
        break;
    case ZI_ID_DELETE_ALL: {
        wchar_t dir[MAX_PATH];

        if (zi_ask(app, L"Are you sure, all _Removed photos will be deleted from the server?",
                   MB_YESNO | MB_ICONWARNING) != IDYES) {
            break;
        }
        if (!zi_current_folder(app, dir, MAX_PATH)) {
            break;
        }
        {
            wchar_t *slash = wcsrchr(dir, L'\\');
            const wchar_t *parent;

            if (!slash || _wcsicmp(slash + 1, L"_Removed") != 0) {
                zi_notice(app, L"Delete ALL runs only in Photos\\_Removed on the open server.");
                break;
            }
            *slash = L'\0';
            parent = wcsrchr(dir, L'\\');
            parent = parent ? parent + 1 : dir;
            if (_wcsicmp(parent, L"Photos") != 0) {
                zi_notice(app, L"Delete ALL runs only in Photos\\_Removed on the open server.");
                break;
            }
            *slash = L'\\';
        }
        if (zi_current_folder(app, dir, MAX_PATH)) {
            zi_delete_tree_files(dir);
            zi_grid_load(app);
        }
        break;
    }
    case ZI_ID_MERGE_H:
        if (app->merge_open) {
            zi_merge_arm(app, 0);
        } else {
            app->merge_vertical = 0;
            zi_redraw(app);
        }
        break;
    case ZI_ID_MERGE_V:
        if (app->merge_open) {
            zi_merge_arm(app, 1);
        } else {
            app->merge_vertical = 1;
            zi_redraw(app);
        }
        break;
    case ZI_ID_MERGE_OK:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not merge photos.");
            break;
        }
        if (app->merge_open) {
            zi_merge_accept(app);
        } else {
            zi_merge_arm(app, app->merge_vertical);
        }
        break;
    case ZI_ID_MERGE_CANCEL:
        zi_merge_cancel(app);
        break;
    case ZI_ID_MERGE_FIT:
        zi_merge_fit(app, 0);
        break;
    case ZI_ID_MERGE_FULL:
        zi_merge_fit(app, 1);
        break;
    default:
        break;
    }
}

static void zi_menu_label(const wchar_t *src, wchar_t *dest, size_t cap) {
    size_t n = 0;

    if (!src) {
        src = L"";
    }
    while (*src && n + 2 < cap) {
        if (*src == L'&' && n + 3 < cap) {
            dest[n++] = L'&';
        }
        dest[n++] = *src++;
    }
    dest[n] = L'\0';
}

static int zi_paste_targets(const ZiApp *app, int index) {
    int i;
    int count = 0;

    if (!app->has_copied || index < 0 || index >= app->file_count) {
        return 0;
    }
    if (app->file_mark[index]) {
        for (i = 0; i < app->file_count; i++) {
            if (app->file_mark[i] && !app->files[i].video) {
                count++;
            }
        }
        return count;
    }
    return app->files[index].video ? 0 : 1;
}

static void zi_release_openers(IAssocHandler **handlers, int count) {
    int i;

    for (i = 0; i < count; i++) {
        if (handlers[i]) {
            handlers[i]->lpVtbl->Release(handlers[i]);
            handlers[i] = NULL;
        }
    }
}

static int zi_opener_known(IAssocHandler **handlers, int count, const wchar_t *exe) {
    int i;

    for (i = 0; i < count; i++) {
        LPWSTR name = NULL;

        if (SUCCEEDED(handlers[i]->lpVtbl->GetName(handlers[i], &name)) && name) {
            int same = _wcsicmp(name, exe) == 0;

            CoTaskMemFree(name);
            if (same) {
                return 1;
            }
        }
    }
    return 0;
}

static void zi_collect_openers(const wchar_t *path, IAssocHandler **handlers, int *count) {
    wchar_t self_path[MAX_PATH];
    const wchar_t *ext;
    int pass;

    *count = 0;
    self_path[0] = L'\0';
    GetModuleFileNameW(NULL, self_path, MAX_PATH);
    ext = wcsrchr(path, L'.');
    if (!ext || !ext[1]) {
        return;
    }
    for (pass = 0; pass < 2 && *count == 0; pass++) {
        IEnumAssocHandlers *enumerator = NULL;
        ASSOC_FILTER filter = pass == 0 ? ASSOC_FILTER_RECOMMENDED : ASSOC_FILTER_NONE;

        if (FAILED(SHAssocEnumHandlers(ext, filter, &enumerator)) || !enumerator) {
            continue;
        }
        for (;;) {
            IAssocHandler *handler = NULL;
            LPWSTR exe = NULL;
            ULONG fetched = 0;
            int skip;

            if (enumerator->lpVtbl->Next(enumerator, 1, &handler, &fetched) != S_OK || !handler) {
                break;
            }
            skip = 0;
            if (FAILED(handler->lpVtbl->GetName(handler, &exe)) || !exe || !exe[0]) {
                skip = 1;
            } else if (_wcsicmp(exe, self_path) == 0 || zi_opener_known(handlers, *count, exe)) {
                skip = 1;
            }
            if (exe) {
                CoTaskMemFree(exe);
            }
            if (skip || *count >= ZI_CTX_APPS) {
                handler->lpVtbl->Release(handler);
                if (*count >= ZI_CTX_APPS) {
                    break;
                }
                continue;
            }
            handlers[(*count)++] = handler;
        }
        enumerator->lpVtbl->Release(enumerator);
    }
}

static void zi_opener_name(IAssocHandler *handler, wchar_t *dest, size_t cap) {
    LPWSTR name = NULL;

    dest[0] = L'\0';
    if (SUCCEEDED(handler->lpVtbl->GetUIName(handler, &name)) && name && name[0]) {
        zi_menu_label(name, dest, cap);
        CoTaskMemFree(name);
        return;
    }
    if (name) {
        CoTaskMemFree(name);
        name = NULL;
    }
    if (SUCCEEDED(handler->lpVtbl->GetName(handler, &name)) && name && name[0]) {
        const wchar_t *base = wcsrchr(name, L'\\');

        base = (base && base[1]) ? base + 1 : name;
        zi_menu_label(base, dest, cap);
        CoTaskMemFree(name);
        return;
    }
    if (name) {
        CoTaskMemFree(name);
    }
    wcscpy_s(dest, cap, L"Application");
}

static HRESULT zi_item_data(HWND hwnd, const wchar_t *path, IDataObject **out) {
    PIDLIST_ABSOLUTE pidl = NULL;
    IShellFolder *folder = NULL;
    PCUITEMID_CHILD child = NULL;
    HRESULT hr;

    *out = NULL;
    hr = SHParseDisplayName(path, NULL, &pidl, 0, NULL);
    if (FAILED(hr) || !pidl) {
        return hr;
    }
    hr = SHBindToParent(pidl, &IID_IShellFolder, (void **)&folder, &child);
    if (SUCCEEDED(hr) && folder && child) {
        hr = folder->lpVtbl->GetUIObjectOf(folder, hwnd, 1, &child, &IID_IDataObject, NULL, (void **)out);
    }
    if (folder) {
        folder->lpVtbl->Release(folder);
    }
    CoTaskMemFree(pidl);
    return hr;
}

static void zi_open_with_exe(ZiApp *app, const wchar_t *exe, const wchar_t *path) {
    wchar_t params[MAX_PATH + 8];
    HINSTANCE opened;

    swprintf_s(params, MAX_PATH + 8, L"\"%s\"", path);
    opened = ShellExecuteW(app->hwnd, NULL, exe, params, NULL, SW_SHOWNORMAL);
    if ((INT_PTR)opened <= 32) {
        zi_notice(app, L"That application could not open the file.");
    }
}

static void zi_run_opener(ZiApp *app, IAssocHandler *handler, const wchar_t *path) {
    IDataObject *data = NULL;
    HRESULT hr = E_FAIL;

    if (SUCCEEDED(zi_item_data(app->hwnd, path, &data)) && data) {
        hr = handler->lpVtbl->Invoke(handler, data);
        data->lpVtbl->Release(data);
    }
    if (FAILED(hr)) {
        LPWSTR exe = NULL;

        if (SUCCEEDED(handler->lpVtbl->GetName(handler, &exe)) && exe && exe[0]) {
            zi_open_with_exe(app, exe, path);
        } else {
            zi_notice(app, L"That application could not open the file.");
        }
        if (exe) {
            CoTaskMemFree(exe);
        }
    }
}

static void zi_show_in_explorer(ZiApp *app, const wchar_t *path) {
    PIDLIST_ABSOLUTE pidl = NULL;
    HRESULT hr;

    hr = SHParseDisplayName(path, NULL, &pidl, 0, NULL);
    if (SUCCEEDED(hr) && pidl) {
        hr = SHOpenFolderAndSelectItems(pidl, 0, NULL, 0);
        CoTaskMemFree(pidl);
    }
    if (FAILED(hr)) {
        zi_notice(app, L"That file could not be shown in Explorer.");
    }
}

static void zi_size_label(const wchar_t *path, wchar_t *dest, size_t cap) {
    WIN32_FILE_ATTRIBUTE_DATA info;
    unsigned long long bytes;

    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &info)) {
        wcscpy_s(dest, cap, L"Size unavailable");
        return;
    }
    bytes = ((unsigned long long)info.nFileSizeHigh << 32) | info.nFileSizeLow;
    swprintf_s(dest, cap, L"%.1f MB", (double)bytes / 1000000.0);
}

static void zi_rename_clicked_file(ZiApp *app, int index) {
    wchar_t name[ZI_NAME];
    const wchar_t *leaf;

    if (!app || index < 0 || index >= app->file_count) {
        return;
    }
    if (zi_servers_blocks_edit(app)) {
        zi_notice(app, L"This mirror server does not rename photos.");
        return;
    }
    leaf = wcsrchr(app->files[index].path, L'\\');
    leaf = (leaf && leaf[1]) ? leaf + 1 : app->files[index].name;
    wcscpy_s(name, ZI_NAME, leaf);
    if (!zi_ask_name(app->hwnd, L"Rename", name, ZI_NAME)) {
        return;
    }
    {
        wchar_t old_path[MAX_PATH];
        wchar_t dest[MAX_PATH];

        wcscpy_s(old_path, MAX_PATH, app->files[index].path);
        if (!zi_rename_file(app, old_path, name, app->source_server ? 1 : 0)) {
            return;
        }
        if (app->source_server) {
            const wchar_t *slash = wcsrchr(old_path, L'\\');

            if (slash) {
                swprintf_s(dest, MAX_PATH, L"%.*s\\%s", (int)(slash - old_path), old_path, name);
                zi_servers_after_rename(app, old_path, dest, 0);
            }
        }
        zi_grid_load(app);
    }
}

static void zi_rename_clicked_folder(ZiApp *app, int index) {
    wchar_t path[MAX_PATH];
    wchar_t name[ZI_NAME];
    int parent;

    if (!app || index < 0 || index >= app->folder_count) {
        return;
    }
    if (zi_servers_blocks_edit(app)) {
        zi_notice(app, L"This mirror server does not rename folders.");
        return;
    }
    if (!zi_node_dir(app, index, path, MAX_PATH)) {
        return;
    }
    parent = app->folders[index].parent;
    wcscpy_s(name, ZI_NAME, app->folders[index].name);
    if (!zi_ask_name(app->hwnd, L"Rename", name, ZI_NAME)) {
        return;
    }
    {
        wchar_t old_path[MAX_PATH];
        wchar_t dest[MAX_PATH];
        const wchar_t *slash;

        wcscpy_s(old_path, MAX_PATH, path);
        if (!zi_rename_folder(app, old_path, name, app->source_server ? 1 : 0)) {
            return;
        }
        slash = wcsrchr(old_path, L'\\');
        if (app->source_server && slash) {
            swprintf_s(dest, MAX_PATH, L"%.*s\\%s", (int)(slash - old_path), old_path, name);
            zi_servers_after_rename(app, old_path, dest, 1);
        }
    }
    if (parent < 0) {
        zi_list_folders(app);
    } else if (parent < app->folder_count) {
        app->folders[parent].loaded = 0;
        zi_expand_folder(app, parent);
    }
    zi_redraw(app);
}

static void zi_show_folder_menu(ZiApp *app, int index, int x, int y) {
    HMENU menu;
    POINT pt;
    int cmd;

    if (index < 0 || index >= app->folder_count) {
        return;
    }
    menu = CreatePopupMenu();
    if (!menu) {
        return;
    }
    AppendMenuW(menu, MF_STRING | (zi_servers_blocks_edit(app) ? MF_GRAYED : MF_ENABLED), ZI_CMD_CTX_RENAME, L"Rename");
    pt.x = x;
    pt.y = y;
    ClientToScreen(app->hwnd, &pt);
    SetForegroundWindow(app->hwnd);
    cmd = TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                         pt.x, pt.y, 0, app->hwnd, NULL);
    PostMessageW(app->hwnd, WM_NULL, 0, 0);
    DestroyMenu(menu);
    if (cmd == ZI_CMD_CTX_RENAME) {
        zi_rename_clicked_folder(app, index);
    }
}

static void zi_show_file_menu(ZiApp *app, int index, int x, int y) {
    IAssocHandler *handlers[ZI_CTX_APPS];
    int handler_count = 0;
    int video;
    int i;
    int cmd;
    HMENU menu;
    HMENU open_in;
    POINT pt;
    const wchar_t *path;
    wchar_t label[160];
    wchar_t size_text[64];

    if (index < 0 || index >= app->file_count) {
        return;
    }
    path = app->files[index].path;
    video = app->files[index].video;
    zi_collect_openers(path, handlers, &handler_count);
    menu = CreatePopupMenu();
    open_in = CreatePopupMenu();
    if (!menu || !open_in) {
        if (menu) {
            DestroyMenu(menu);
        }
        if (open_in) {
            DestroyMenu(open_in);
        }
        zi_release_openers(handlers, handler_count);
        return;
    }
    if (video) {
        AppendMenuW(menu, MF_STRING, ZI_CMD_CTX_PLAY, L"Play");
        if (handler_count > 0) {
            wchar_t app_name[128];

            zi_opener_name(handlers[0], app_name, 128);
            swprintf_s(label, 160, L"Open with %s", app_name);
            AppendMenuW(menu, MF_STRING, ZI_CMD_CTX_OPEN, label);
        } else {
            AppendMenuW(menu, MF_STRING, ZI_CMD_CTX_OPEN, L"Open");
        }
    } else if (zi_servers_blocks_edit(app)) {
        if (app->files[index].orphan) {
            AppendMenuW(menu, MF_STRING, ZI_CMD_CTX_RECOVER, L"Recover");
            AppendMenuW(menu, MF_STRING, ZI_CMD_CTX_DISCARD, L"Discard photo");
        } else {
            AppendMenuW(menu, MF_STRING, ZI_CMD_CTX_EDIT_LIB, L"Edit in Library");
        }
    } else {
        AppendMenuW(menu, MF_STRING, ZI_CMD_CTX_EDIT, L"Edit Image");
    }
    AppendMenuW(menu, MF_STRING, ZI_CMD_CTX_REVEAL, L"Show in Explorer");
    if (!video) {
        AppendMenuW(open_in, MF_STRING, ZI_CMD_CTX_EDIT, L"ZImager");
    }
    if (handler_count == 0 && video) {
        AppendMenuW(open_in, MF_GRAYED | MF_STRING, ZI_CMD_CTX_SIZE, L"No application");
    }
    for (i = 0; i < handler_count; i++) {
        zi_opener_name(handlers[i], label, 160);
        AppendMenuW(open_in, MF_STRING, (UINT_PTR)(ZI_CMD_CTX_APP0 + i), label);
    }
    AppendMenuW(menu, MF_POPUP, (UINT_PTR)open_in, video ? L"Open With" : L"Open In");
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    AppendMenuW(menu, MF_STRING | (video ? MF_GRAYED : MF_ENABLED), ZI_CMD_CTX_COPY, L"Copy settings");
    AppendMenuW(menu, MF_STRING | (zi_paste_targets(app, index) > 0 && !zi_servers_blocks_edit(app) ? MF_ENABLED : MF_GRAYED),
                ZI_CMD_CTX_PASTE, L"Paste settings");
    if (!app->merge_open) {
        AppendMenuW(menu, MF_STRING | (zi_servers_blocks_edit(app) ? MF_GRAYED : MF_ENABLED), ZI_CMD_CTX_RENAME, L"Rename");
    }
    if (zi_servers_blocks_edit(app)) {
        int orphan_n = 0;
        int n;

        for (n = 0; n < app->file_count; n++) {
            if (app->files[n].orphan) {
                orphan_n++;
            }
        }
        if (orphan_n > 0) {
            AppendMenuW(menu, MF_STRING, ZI_CMD_CTX_DISCARD_ALL, L"Discard all Orphans");
        }
    }
    AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
    zi_size_label(path, size_text, 64);
    AppendMenuW(menu, MF_GRAYED | MF_STRING, ZI_CMD_CTX_SIZE, size_text);
    if (app->source_server && app->library_section == 0 && !app->events_open && !app->reorg_open) {
        UINT flags = MF_STRING;

        if (!zi_library_can_remove(app, index)) {
            flags |= MF_GRAYED;
        }
        AppendMenuW(menu, MF_SEPARATOR, 0, NULL);
        AppendMenuW(menu, flags, ZI_CMD_CTX_REMOVE, L"Remove from library");
    }
    pt.x = x;
    pt.y = y;
    ClientToScreen(app->hwnd, &pt);
    SetForegroundWindow(app->hwnd);
    cmd = TrackPopupMenu(menu, TPM_LEFTALIGN | TPM_TOPALIGN | TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY,
                         pt.x, pt.y, 0, app->hwnd, NULL);
    PostMessageW(app->hwnd, WM_NULL, 0, 0);
    if (cmd == ZI_CMD_CTX_EDIT || cmd == ZI_CMD_CTX_PLAY) {
        zi_grid_select_only(app, index);
        zi_editor_open_path(app, path);
    } else if (cmd == ZI_CMD_CTX_EDIT_LIB) {
        wchar_t opened[MAX_PATH];
        int flags = zi_servers_edit_library(app, index, opened, MAX_PATH);

        zi_server_follow(app, flags);
        if (opened[0]) {
            zi_editor_open_path(app, opened);
        }
    } else if (cmd == ZI_CMD_CTX_RECOVER) {
        zi_servers_recover(app, index);
        zi_grid_load(app);
        zi_redraw(app);
    } else if (cmd == ZI_CMD_CTX_DISCARD || cmd == ZI_CMD_CTX_DISCARD_ALL) {
        zi_servers_discard(app, index, cmd == ZI_CMD_CTX_DISCARD_ALL);
        app->file_dir[0] = L'\0';
        zi_grid_load(app);
        zi_redraw(app);
    } else if (cmd == ZI_CMD_CTX_RENAME) {
        zi_rename_clicked_file(app, index);
    } else if (cmd == ZI_CMD_CTX_REVEAL) {
        zi_show_in_explorer(app, path);
    } else if (cmd == ZI_CMD_CTX_OPEN) {
        if (handler_count > 0) {
            zi_run_opener(app, handlers[0], path);
        } else {
            HINSTANCE opened = ShellExecuteW(app->hwnd, L"open", path, NULL, NULL, SW_SHOWNORMAL);

            if ((INT_PTR)opened <= 32) {
                zi_notice(app, L"That file could not be opened.");
            }
        }
    } else if (cmd == ZI_CMD_CTX_COPY) {
        zi_editor_copy_path(app, path);
    } else if (cmd == ZI_CMD_CTX_PASTE) {
        zi_editor_paste_index(app, index);
    } else if (cmd == ZI_CMD_CTX_REMOVE) {
        zi_library_remove(app, index);
    } else if (cmd >= ZI_CMD_CTX_APP0 && cmd < ZI_CMD_CTX_APP0 + handler_count) {
        zi_run_opener(app, handlers[cmd - ZI_CMD_CTX_APP0], path);
    }
    DestroyMenu(menu);
    zi_release_openers(handlers, handler_count);
}

static void zi_on_command(ZiApp *app, int cmd) {
    switch (cmd) {
    case ZI_CMD_OPEN_FILE:
        zi_open_file(app);
        break;
    case ZI_CMD_OPEN_FOLDER:
        zi_open_folder(app);
        break;
    case ZI_CMD_SAVE:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not take edits.");
            break;
        }
        zi_editor_save(app);
        break;
    case ZI_CMD_SAVE_AS:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not take edits.");
            break;
        }
        zi_editor_save_as(app);
        break;
    case ZI_CMD_EXIT:
        DestroyWindow(app->hwnd);
        break;
    case ZI_CMD_FOLDER_VIEW:
        zi_show_folder(app);
        break;
    case ZI_CMD_IMAGE_VIEW:
        zi_show_image(app);
        break;
    case ZI_CMD_DISK:
        app->notice[0] = L'\0';
        zi_show_source(app, 0);
        zi_watch_server(app);
        zi_redraw(app);
        break;
    case ZI_CMD_SERVER:
        app->notice[0] = L'\0';
        zi_show_source(app, 1);
        zi_watch_server(app);
        zi_redraw(app);
        break;
    case ZI_CMD_SUBFOLDER:
        app->subfolders = !app->subfolders;
        zi_redraw(app);
        break;
    case ZI_CMD_CHOOSE_LIBRARY:
        zi_choose_library(app);
        break;
    case ZI_CMD_PAIR: {
        wchar_t message[192];

        zi_prompt_share(app);
        if (!app->library_root[0]) {
            zi_notice(app, L"Sign in to \\\\192.168.1.147\\BackupData, then choose the PhotoVideoAudio folder.");
            break;
        }
        zi_helper_pair(app->library_root, message, 192);
        zi_notice(app, message);
        zi_helper_refresh(app->hwnd);
        break;
    }
    case ZI_CMD_CLEAN:
        zi_library_clean(app);
        break;
    case ZI_CMD_UNDO:
        if (zi_servers_blocks_edit(app)) {
            break;
        }
        zi_editor_undo(app);
        break;
    case ZI_CMD_REDO:
        if (zi_servers_blocks_edit(app)) {
            break;
        }
        zi_editor_redo(app);
        break;
    case ZI_CMD_COPY:
        zi_editor_copy(app);
        break;
    case ZI_CMD_PASTE:
        if (zi_servers_blocks_edit(app)) {
            zi_notice(app, L"This mirror server does not take edits.");
            break;
        }
        zi_editor_paste(app);
        break;
    case ZI_CMD_ROT_LEFT:
        if (zi_servers_blocks_edit(app)) {
            break;
        }
        zi_editor_rotate(app, 0);
        break;
    case ZI_CMD_ROT_RIGHT:
        if (zi_servers_blocks_edit(app)) {
            break;
        }
        zi_editor_rotate(app, 1);
        break;
    case ZI_CMD_FLIP_H:
        if (zi_servers_blocks_edit(app)) {
            break;
        }
        zi_editor_flip(app, 1);
        break;
    case ZI_CMD_FLIP_V:
        if (zi_servers_blocks_edit(app)) {
            break;
        }
        zi_editor_flip(app, 0);
        break;
    case ZI_CMD_ABOUT:
        zi_about(app->hwnd);
        break;
    case ZI_CMD_ADD_SERVER:
        zi_add_server(app);
        break;
    default: {
        int flags = zi_servers_command(app, cmd);

        if (flags) {
            zi_server_follow(app, flags);
        }
        break;
    }
    }
}

static void zi_zoom_drag(ZiApp *app, int x) {
    RECT rc;
    int i;
    int span;
    int origin;
    double t;

    for (i = 0; i < app->ctrl_count; i++) {
        if (app->ctrls[i].id != ZI_ID_ZOOM_TRACK) {
            continue;
        }
        rc = app->ctrls[i].rc;
        origin = rc.left + zi_px(app, 6);
        span = (rc.right - rc.left) - zi_px(app, 12);
        if (span < 1) {
            span = 1;
        }
        t = (double)(x - origin) / (double)span;
        zi_editor_set_zoom_pos(app, t);
        zi_editor_format_zoom(app);
        if (app->hwnd) {
            InvalidateRect(app->hwnd, NULL, FALSE);
        }
        return;
    }
}

static void zi_spectrum_drag(ZiApp *app, int x) {
    int i;
    int width;
    double next;

    if (app->slider_index < 0 || app->slider_index > 2) {
        return;
    }
    for (i = 0; i < app->ctrl_count; i++) {
        if (app->ctrls[i].id != ZI_ID_SPECTRUM) {
            continue;
        }
        width = app->ctrls[i].rc.right - app->ctrls[i].rc.left;
        if (width < 2) {
            return;
        }
        next = app->spectrum_origin + (double)(x - app->spectrum_down_x) / (double)width;
        zi_editor_set_slider(app, app->slider_index, next);
        return;
    }
}

static int g_touch_drag;
static int g_curve_on;
static int g_curve_index;
static ZiCurves g_curve_edit;

static ZiCurve *zi_drag_curve(void) {
    if (g_curve_edit.master.count < 0) {
        zi_curves_identity(&g_curve_edit);
    }
    if (g_app.curve_channel == 1) {
        return &g_curve_edit.red;
    }
    if (g_app.curve_channel == 2) {
        return &g_curve_edit.green;
    }
    if (g_app.curve_channel == 3) {
        return &g_curve_edit.blue;
    }
    return &g_curve_edit.master;
}

static void zi_curve_end(ZiApp *app, int commit) {
    if (!g_curve_on) {
        return;
    }
    g_curve_on = 0;
    zi_editor_curve_apply(app, &g_curve_edit, commit);
    if (!app->drag_split && !app->drag_pan && !app->drag_zoom && !app->drag_preview &&
        !app->drag_slider && !app->drag_spectrum && !app->drag_crop && !g_touch_drag) {
        ReleaseCapture();
    }
}

static void zi_touch_slider_drag(ZiApp *app, int x) {
    int i;
    RECT label;
    RECT track;
    RECT value;
    double span;
    double t;

    if (!g_touch_drag) {
        return;
    }
    for (i = 0; i < app->ctrl_count; i++) {
        if (app->ctrls[i].id != g_touch_drag) {
            continue;
        }
        zi_slider_geometry(app, &app->ctrls[i].rc, &label, &track, &value);
        span = (double)(track.right - track.left);
        if (span < 1) {
            span = 1;
        }
        t = (double)(x - track.left) / span;
        if (t < 0) {
            t = 0;
        }
        if (t > 1) {
            t = 1;
        }
        if (g_touch_drag == ZI_ID_TOUCH_SIZE) {
            zi_editor_touch_size_set(app, 8 + (int)(t * 192.0 + 0.5), 0);
        } else if (g_touch_drag == ZI_ID_SCRATCH_AMOUNT) {
            zi_editor_touch_amount_set(app, 1, (float)t);
        } else {
            zi_editor_touch_amount_set(app, 0, (float)t);
        }
        return;
    }
}

static void zi_slider_drag(ZiApp *app, int x) {
    RECT label;
    RECT track;
    RECT value;
    const ZiSliderSpec *spec;
    int i;
    double span;
    double t;

    for (i = 0; i < app->ctrl_count; i++) {
        if (app->ctrls[i].id != ZI_ID_SLIDER || app->ctrls[i].extra != app->slider_index) {
            continue;
        }
        zi_slider_geometry(app, &app->ctrls[i].rc, &label, &track, &value);
        span = (double)(track.right - track.left);
        if (span < 1) {
            span = 1;
        }
        t = (double)(x - track.left) / span;
        if (t < 0) {
            t = 0;
        }
        if (t > 1) {
            t = 1;
        }
        spec = zi_slider_spec(app->slider_index);
        zi_editor_set_slider(app, app->slider_index, spec->min_value + t * (spec->max_value - spec->min_value));
        return;
    }
}

static void zi_release_drag(ZiApp *app) {
    int commit = app->drag_slider;
    int crop = app->drag_crop;
    int scratch = app->scratch_drag;
    int amount = app->amount_drag;

    if (!app->drag_split && !app->drag_pan && !app->drag_zoom && !app->drag_preview &&
        !app->drag_slider && !app->drag_spectrum && !crop && !scratch && !amount && !g_touch_drag) {
        return;
    }
    app->drag_split = 0;
    app->drag_pan = 0;
    app->drag_zoom = 0;
    app->drag_preview = 0;
    app->drag_slider = 0;
    app->drag_spectrum = 0;
    app->drag_crop = 0;
    if (commit) {
        zi_editor_slider_commit(app);
    }
    if (crop) {
        zi_editor_crop_end(app);
    }
    if (g_touch_drag == ZI_ID_DUST_AMOUNT || g_touch_drag == ZI_ID_SCRATCH_AMOUNT || amount) {
        zi_editor_touch_amount_end(app);
    }
    g_touch_drag = 0;
    if (scratch) {
        zi_editor_scratch_finish(app);
    }
    ReleaseCapture();
}

static void zi_drag_split(ZiApp *app) {
    POINT pt;
    int delta;
    int proposed;

    if (!app->drag_split) {
        return;
    }
    GetCursorPos(&pt);
    delta = MulDiv(pt.x - app->drag_anchor_x, 96, (int)app->dpi);
    proposed = app->drag_anchor_width + delta;
    if (proposed < ZI_SIDEBAR_MIN) {
        proposed = ZI_SIDEBAR_MIN;
    }
    if (app->source_server) {
        app->library_width = proposed;
    } else {
        app->tree_width = proposed;
    }
    zi_redraw(app);
}

static void zi_on_wheel(ZiApp *app, int delta, POINT pt) {
    int step = delta > 0 ? -1 : 1;
    int row;

    ScreenToClient(app->hwnd, &pt);
    zi_layout_now(app);
    row = zi_px(app, ZI_ROW_H);
    if (app->events_open && PtInRect(&app->regions.canvas, pt)) {
        zi_library_wheel(app, delta);
        return;
    }
    if (PtInRect(&app->regions.canvas, pt) && zi_grid_active(app) && !app->merge_open) {
        zi_grid_wheel(app, delta);
        return;
    }
    if (PtInRect(&app->regions.canvas, pt) && !zi_showing_folder(app)) {
        zi_editor_wheel(app, pt.x, pt.y, delta);
        return;
    }
    if (PtInRect(&app->regions.sidebar, pt)) {
        app->folder_scroll += step * 3;
        if (app->folder_scroll < 0) {
            app->folder_scroll = 0;
        }
        zi_redraw(app);
        return;
    }
    if (PtInRect(&app->regions.right, pt) && zi_showing_folder(app) && !app->events_open && !app->reorg_open &&
        !(app->source_server && app->library_section == 2)) {
        int view = app->regions.right.bottom - app->regions.right.top;
        int max_scroll = app->detail_content - view;

        if (max_scroll < 0) {
            max_scroll = 0;
        }
        app->detail_scroll += step * row * 3;
        if (app->detail_scroll < 0) {
            app->detail_scroll = 0;
        }
        if (app->detail_scroll > max_scroll) {
            app->detail_scroll = max_scroll;
        }
        zi_redraw(app);
        return;
    }
    if (PtInRect(&app->regions.right, pt) && !zi_showing_folder(app)) {
        app->inspector_scroll += step * row;
        if (app->inspector_scroll < 0) {
            app->inspector_scroll = 0;
        }
        zi_redraw(app);
    }
}

static LRESULT CALLBACK zi_wndproc(HWND hwnd, UINT msg, WPARAM wparam, LPARAM lparam) {
    ZiApp *app = (ZiApp *)GetWindowLongPtrW(hwnd, GWLP_USERDATA);

    switch (msg) {
    case WM_NCCREATE:
        g_app.hwnd = hwnd;
        g_app.dpi = GetDpiForWindow(hwnd);
        if (g_app.dpi == 0) {
            g_app.dpi = 96;
        }
        zi_rebuild_fonts(&g_app);
        zi_make_brushes(&g_app);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, (LONG_PTR)&g_app);
        return TRUE;
    case WM_CREATE:
        zi_restore_disk_folder(&g_app);
        zi_set_title(&g_app);
        zi_helper_refresh(hwnd);
        zi_library_startup(hwnd);
        return 0;
    case WM_TIMER:
        if (g_modal) {
            return 0;
        }
        if (wparam == 3 && app) {
            zi_media_on_timer(app);
            return 0;
        }
        if (wparam == 1 && app && app->source_server) {
            zi_helper_refresh(hwnd);
            zi_library_refresh_pass(app);
        } else if (wparam == 2 && app) {
            zi_library_on_timer(app);
        }
        return 0;
    case ZI_WM_HELPER: {
        ZiHelperNote *note = (ZiHelperNote *)lparam;
        if (note && app) {
            app->helper_online = note->online;
            app->helper_safe = note->safe;
            if (note->line[0]) {
                wcscpy_s(app->helper_line, 192, note->line);
            }
            if (note->online) {
                int had_library = app->library_root[0] != L'\0';

                zi_adopt_share(app);
                zi_servers_ensure(app);
                if (!had_library && app->library_root[0] && app->source_server) {
                    zi_list_library(app);
                }
            }
            zi_redraw(app);
        }
        free(note);
        return 0;
    }
    case ZI_WM_MIRROR: {
        wchar_t *text = (wchar_t *)lparam;

        if (text && app) {
            wcscpy_s(app->notice, 192, text);
            zi_redraw(app);
        }
        free(text);
        return 0;
    }
    case ZI_WM_THUMB:
        if (app) {
            zi_grid_thumb(app, (ZiThumbNote *)lparam);
        } else if (lparam) {
            ZiThumbNote *note = (ZiThumbNote *)lparam;
            if (note->bitmap) {
                DeleteObject(note->bitmap);
            }
            free(note);
        }
        return 0;
    case ZI_WM_PHOTO:
        if (app) {
            zi_editor_on_photo(app, (ZiPhotoNote *)lparam);
        } else if (lparam) {
            ZiPhotoNote *note = (ZiPhotoNote *)lparam;
            if (note->bitmap) {
                DeleteObject(note->bitmap);
            }
            free(note);
        }
        return 0;
    case ZI_WM_GRADE:
        if (app) {
            zi_editor_on_grade(app, (ZiGradeNote *)lparam);
        } else if (lparam) {
            ZiGradeNote *note = (ZiGradeNote *)lparam;
            if (note->bitmap) {
                DeleteObject(note->bitmap);
            }
            free(note);
        }
        return 0;
    case ZI_WM_AUTO:
        if (app) {
            zi_editor_on_auto(app, (ZiAutoNote *)lparam);
        } else if (lparam) {
            free((void *)lparam);
        }
        return 0;
    case ZI_WM_DROP:
        if (app) {
            zi_editor_on_drop(app, (ZiDropNote *)lparam);
        } else if (lparam) {
            free((void *)lparam);
        }
        return 0;
    case ZI_WM_DIGEST:
        if (app) {
            zi_editor_on_digest(app, (ZiDigestNote *)lparam);
        } else if (lparam) {
            free((void *)lparam);
        }
        return 0;
    case ZI_WM_TOUCH:
        if (app) {
            zi_editor_on_touch(app, (ZiTouchNote *)lparam);
        } else if (lparam) {
            ZiTouchNote *note = (ZiTouchNote *)lparam;
            free(note->mask);
            free(note);
        }
        return 0;
    case ZI_WM_FACTS:
        if (app) {
            zi_editor_on_facts(app, (ZiFactNote *)lparam);
        } else if (lparam) {
            free((void *)lparam);
        }
        return 0;
    case ZI_WM_LIST:
        if (app) {
            zi_grid_accept(app, (ZiListNote *)lparam);
            zi_editor_sync_details(app);
        } else if (lparam) {
            ZiListNote *note = (ZiListNote *)lparam;
            free(note->files);
            free(note);
        }
        return 0;
    case ZI_WM_LIBRARY:
        zi_library_on_note(app, (void *)lparam);
        return 0;
    case WM_DPICHANGED: {
        RECT *suggested = (RECT *)lparam;
        g_app.dpi = HIWORD(wparam);
        zi_rebuild_fonts(&g_app);
        SetWindowPos(hwnd, NULL, suggested->left, suggested->top,
                     suggested->right - suggested->left, suggested->bottom - suggested->top,
                     SWP_NOZORDER | SWP_NOACTIVATE);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_GETMINMAXINFO:
        if (app && app->dpi) {
            MINMAXINFO *info = (MINMAXINFO *)lparam;
            RECT rc = { 0, 0, zi_px(app, ZI_MIN_W), zi_px(app, ZI_MIN_H) };
            AdjustWindowRectExForDpi(&rc, WS_OVERLAPPEDWINDOW, TRUE, 0, app->dpi);
            info->ptMinTrackSize.x = rc.right - rc.left;
            info->ptMinTrackSize.y = rc.bottom - rc.top;
        }
        return 0;
    case WM_SIZE:
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC hdc = BeginPaint(hwnd, &ps);
        RECT rc;
        GetClientRect(hwnd, &rc);
        zi_chrome_paint(app ? app : &g_app, hdc, &rc);
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_SETCURSOR:
        if (app && LOWORD(lparam) == HTCLIENT) {
            POINT pt;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            zi_layout_now(app);
            if (PtInRect(&app->regions.split, pt)) {
                SetCursor(LoadCursor(NULL, IDC_SIZEWE));
                return TRUE;
            }
            if (!zi_showing_folder(app) && zi_spectrum_handle_at(app, pt.x, pt.y) >= 0) {
                SetCursor(LoadCursor(NULL, IDC_SIZEWE));
                return TRUE;
            }
            if (!zi_showing_folder(app)) {
                HCURSOR cursor = zi_editor_cursor(app, pt.x, pt.y);

                if (cursor) {
                    SetCursor(cursor);
                    return TRUE;
                }
            }
        }
        break;
    case WM_LBUTTONDOWN:
        if (app) {
            int extra = 0;
            int x = GET_X_LPARAM(lparam);
            int y = GET_Y_LPARAM(lparam);
            int id;

            zi_layout_now(app);
            id = zi_library_hittest(app, x, y, &extra);
            if (id != 0) {
                zi_library_click(app, id, extra);
                return 0;
            }
            id = zi_chrome_hittest(app, x, y, &extra);
            if (id == ZI_ID_SPECTRUM) {
                int handle;

                if (zi_servers_blocks_edit(app)) {
                    return 0;
                }
                handle = zi_spectrum_handle_at(app, x, y);
                if (handle >= 0) {
                    app->drag_spectrum = 1;
                    app->drag_slider = 1;
                    app->slider_index = handle;
                    app->spectrum_origin = zi_slider_get(&app->edit, handle);
                    app->spectrum_down_x = x;
                    SetCapture(hwnd);
                }
                return 0;
            }
            if (id == ZI_ID_SLIDER) {
                if (zi_servers_blocks_edit(app)) {
                    return 0;
                }
                app->drag_slider = 1;
                app->slider_index = extra;
                SetCapture(hwnd);
                zi_slider_drag(app, x);
                return 0;
            }
            if (id == ZI_ID_TOUCH_SIZE || id == ZI_ID_DUST_AMOUNT || id == ZI_ID_SCRATCH_AMOUNT) {
                g_touch_drag = id;
                if (id == ZI_ID_DUST_AMOUNT) {
                    zi_editor_touch_amount_begin(app, 0);
                } else if (id == ZI_ID_SCRATCH_AMOUNT) {
                    zi_editor_touch_amount_begin(app, 1);
                }
                SetCapture(hwnd);
                zi_touch_slider_drag(app, x);
                return 0;
            }
            if (id == ZI_ID_ZOOM_TRACK) {
                app->drag_zoom = 1;
                SetCapture(hwnd);
                zi_zoom_drag(app, x);
                return 0;
            }
            if (id == ZI_ID_NONE && zi_grid_preview_hit(app, x, y)) {
                app->drag_preview = 1;
                SetCapture(hwnd);
                zi_grid_preview_drag(app, x);
                return 0;
            }
            if (id == ZI_ID_CURVE_GRAPH) {
                double nx = 0;
                double ny = 0;
                int index = -1;

                if (zi_curve_point_at(app, x, y, &index, &nx, &ny)) {
                    g_curve_edit = app->edit.curves;
                    if (index < 0) {
                        index = zi_curve_insert(zi_drag_curve(), nx);
                    }
                    g_curve_index = index;
                    g_curve_on = 1;
                    if (index >= 0) {
                        zi_curve_move(zi_drag_curve(), index, nx, ny);
                    }
                    zi_editor_curve_apply(app, &g_curve_edit, 0);
                    SetCapture(hwnd);
                }
                return 0;
            }
            if (id == ZI_ID_NONE && app->merge_open &&
                zi_merge_pointer(app, x, y, 1, (GetKeyState(VK_MENU) & 0x8000) != 0, app->space_down)) {
                SetCapture(hwnd);
                return 0;
            }
            if (id == ZI_ID_NONE && app->video_open && zi_media_click(app, x, y)) {
                return 0;
            }
            if (id == ZI_ID_NONE && zi_grid_click(app, x, y)) {
                zi_editor_sync_details(app);
                return 0;
            }
            if (id == ZI_ID_NONE && zi_editor_mouse_down(app, x, y, 0)) {
                return 0;
            }
            zi_on_click(app, id, extra, x);
        }
        return 0;
    case WM_LBUTTONDBLCLK:
        if (app) {
            int extra = 0;
            int index;
            int x = GET_X_LPARAM(lparam);
            int y = GET_Y_LPARAM(lparam);
            int id;

            zi_layout_now(app);
            id = zi_library_hittest(app, x, y, &extra);
            if (id != 0) {
                zi_library_click(app, id, extra);
                return 0;
            }
            id = zi_chrome_hittest(app, x, y, &extra);
            if (id == ZI_ID_SPECTRUM) {
                int handle;

                if (zi_servers_blocks_edit(app)) {
                    return 0;
                }
                handle = zi_spectrum_handle_at(app, x, y);
                if (handle >= 0) {
                    zi_editor_spectrum_reset(app, handle);
                }
                return 0;
            }
            if (id == ZI_ID_SLIDER) {
                if (zi_servers_blocks_edit(app)) {
                    return 0;
                }
                zi_editor_slider_reset(app, extra);
                return 0;
            }
            if (id == ZI_ID_TOUCH_SIZE) {
                zi_editor_touch_size_set(app, 48, 1);
                return 0;
            }
            if (id == ZI_ID_CURVE_GRAPH) {
                double nx = 0;
                double ny = 0;
                int point = -1;
                ZiCurve *curve;

                g_curve_on = 0;
                if (!zi_curve_point_at(app, x, y, &point, &nx, &ny) || point < 0) {
                    return 0;
                }
                g_curve_edit = app->edit.curves;
                curve = zi_drag_curve();
                if (point == 0 || point == curve->count - 1) {
                    zi_curve_reset_end(curve, point);
                } else {
                    zi_curve_remove(curve, point);
                }
                zi_editor_curve_apply(app, &g_curve_edit, 1);
                return 0;
            }
            if (id == ZI_ID_DUST_AMOUNT || id == ZI_ID_SCRATCH_AMOUNT) {
                zi_editor_touch_amount_begin(app, id == ZI_ID_SCRATCH_AMOUNT);
                zi_editor_touch_amount_set(app, id == ZI_ID_SCRATCH_AMOUNT, 1.0f);
                zi_editor_touch_amount_end(app);
                return 0;
            }
            index = zi_grid_index_at(app, x, y);
            if (index >= 0) {
                zi_grid_select_only(app, index);
                zi_editor_open_path(app, app->files[index].path);
                InvalidateRect(hwnd, NULL, FALSE);
            }
        }
        return 0;
    case WM_RBUTTONDOWN:
        if (app) {
            int x = GET_X_LPARAM(lparam);
            int y = GET_Y_LPARAM(lparam);
            int index;

            zi_layout_now(app);
            {
                int extra = 0;
                int hit = zi_chrome_hittest(app, x, y, &extra);

                if (hit == ZI_ID_TREE) {
                    zi_show_folder_menu(app, extra, x, y);
                    return 0;
                }
            }
            index = zi_grid_index_at(app, x, y);
            if (index >= 0 && (GetKeyState(VK_CONTROL) & 0x8000)) {
                zi_grid_click(app, x, y);
                zi_editor_sync_details(app);
                return 0;
            }
            if (index >= 0) {
                zi_show_file_menu(app, index, x, y);
                return 0;
            }
            zi_editor_mouse_down(app, x, y, 1);
        }
        return 0;
    case WM_MOUSEMOVE:
        if (app && g_curve_on) {
            double nx = 0;
            double ny = 0;

            zi_curve_point_at(app, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), NULL, &nx, &ny);
            if (g_curve_index >= 0) {
                zi_curve_move(zi_drag_curve(), g_curve_index, nx, ny);
                zi_editor_curve_apply(app, &g_curve_edit, 0);
            }
        }
        if (app && zi_merge_dragging()) {
            zi_merge_pointer(app, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 1, 0, 1);
        }
        if (app && (app->drag_pan || app->drag_crop || app->spot_tool || app->scratch_tool || app->scratch_drag)) {
            zi_editor_mouse_move(app, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
        }
        if (app && g_touch_drag) {
            zi_touch_slider_drag(app, GET_X_LPARAM(lparam));
        } else if (app && app->drag_zoom) {
            zi_zoom_drag(app, GET_X_LPARAM(lparam));
        } else if (app && app->drag_preview) {
            zi_grid_preview_drag(app, GET_X_LPARAM(lparam));
        } else if (app && app->drag_spectrum) {
            zi_spectrum_drag(app, GET_X_LPARAM(lparam));
        } else if (app && app->drag_slider) {
            zi_slider_drag(app, GET_X_LPARAM(lparam));
        } else if (app && app->drag_split) {
            zi_drag_split(app);
        }
        return 0;
    case WM_LBUTTONUP:
    case WM_CANCELMODE:
        if (app) {
            zi_curve_end(app, 1);
            if (zi_merge_dragging()) {
                zi_merge_pointer(app, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam), 0, 0, 0);
            }
            zi_release_drag(app);
        }
        return 0;
    case WM_KEYDOWN:
        if (app && wparam == VK_SPACE) {
            HWND focus = GetFocus();

            app->space_down = 1;
            if (app->video_open && (focus == app->hwnd || focus == NULL)) {
                zi_media_toggle(app);
            }
            return 0;
        }
        if (app && app->merge_open &&
            (wparam == VK_LEFT || wparam == VK_RIGHT || wparam == VK_UP || wparam == VK_DOWN) &&
            zi_merge_key(app, (int)wparam)) {
            return 0;
        }
        if (app && wparam == VK_LEFT) {
            zi_editor_step(app, -1);
            return 0;
        }
        if (app && wparam == VK_RIGHT) {
            zi_editor_step(app, 1);
            return 0;
        }
        break;
    case WM_KEYUP:
        if (app && wparam == VK_SPACE) {
            app->space_down = 0;
            if (app->drag_pan) {
                app->drag_pan = 0;
                if (!app->drag_split && !app->drag_zoom && !app->drag_preview && !app->drag_slider &&
                    !app->drag_spectrum && !app->drag_crop) {
                    ReleaseCapture();
                }
            }
            return 0;
        }
        break;
    case WM_KILLFOCUS:
        if (app) {
            app->space_down = 0;
        }
        break;
    case WM_MOUSEWHEEL:
        if (app) {
            POINT pt = { GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam) };
            zi_on_wheel(app, GET_WHEEL_DELTA_WPARAM(wparam), pt);
        }
        return 0;
    case WM_VSCROLL:
        if (app && (zi_grid_on_vscroll(app, (HWND)lparam, wparam) ||
                    zi_chrome_on_vscroll(app, (HWND)lparam, wparam))) {
            return 0;
        }
        break;
    case WM_INITMENU:
        if (app) {
            zi_sync_menu(app, (HMENU)wparam);
        }
        return 0;
    case WM_COMMAND:
        if (app) {
            zi_on_command(app, LOWORD(wparam));
        }
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, 1);
        KillTimer(hwnd, 2);
        KillTimer(hwnd, 3);
        zi_media_shutdown();
        zi_remember_disk(&g_app);
        zi_editor_shutdown(&g_app);
        zi_library_shutdown();
        zi_grid_shutdown(&g_app);
        zi_helper_shutdown();
        zi_servers_shutdown();
        zi_free_gdi(&g_app);
        PostQuitMessage(0);
        return 0;
    default:
        break;
    }
    return DefWindowProcW(hwnd, msg, wparam, lparam);
}

static HMENU zi_menu_bar(void) {
    HMENU bar = CreateMenu();
    HMENU file = CreatePopupMenu();
    HMENU edit = CreatePopupMenu();
    HMENU view = CreatePopupMenu();
    HMENU help = CreatePopupMenu();

    AppendMenuW(file, MF_STRING, ZI_CMD_OPEN_FILE, L"Open File\tCtrl+O");
    AppendMenuW(file, MF_STRING, ZI_CMD_OPEN_FOLDER, L"Open Folder");
    AppendMenuW(file, MF_SEPARATOR, 0, NULL);
    AppendMenuW(file, MF_STRING, ZI_CMD_SAVE, L"Save\tCtrl+S");
    AppendMenuW(file, MF_STRING, ZI_CMD_SAVE_AS, L"Save As\tCtrl+Shift+S");
    AppendMenuW(file, MF_SEPARATOR, 0, NULL);
    AppendMenuW(file, MF_STRING, ZI_CMD_EXIT, L"Exit");
    AppendMenuW(edit, MF_STRING, ZI_CMD_UNDO, L"Undo\tCtrl+Z");
    AppendMenuW(edit, MF_STRING, ZI_CMD_REDO, L"Redo\tCtrl+Y");
    AppendMenuW(edit, MF_SEPARATOR, 0, NULL);
    AppendMenuW(edit, MF_STRING, ZI_CMD_COPY, L"Copy\tCtrl+C");
    AppendMenuW(edit, MF_STRING, ZI_CMD_PASTE, L"Paste\tCtrl+V");
    AppendMenuW(view, MF_STRING, ZI_CMD_FOLDER_VIEW, L"Folder View\tCtrl+F");
    AppendMenuW(view, MF_STRING, ZI_CMD_IMAGE_VIEW, L"Edit View\tCtrl+E");
    AppendMenuW(view, MF_SEPARATOR, 0, NULL);
    AppendMenuW(view, MF_STRING, ZI_CMD_ROT_LEFT, L"Rotate Counterclockwise");
    AppendMenuW(view, MF_STRING, ZI_CMD_ROT_RIGHT, L"Rotate Clockwise");
    AppendMenuW(view, MF_STRING, ZI_CMD_FLIP_H, L"Flip Left/Right");
    AppendMenuW(view, MF_STRING, ZI_CMD_FLIP_V, L"Flip Top/Bottom");
    AppendMenuW(view, MF_SEPARATOR, 0, NULL);
    AppendMenuW(view, MF_STRING, ZI_CMD_DISK, L"Disk");
    AppendMenuW(view, MF_STRING, ZI_CMD_SERVER, L"Server");
    AppendMenuW(view, MF_SEPARATOR, 0, NULL);
    AppendMenuW(view, MF_STRING, ZI_CMD_SUBFOLDER, L"Sub-folder");
    AppendMenuW(help, MF_STRING, ZI_CMD_ABOUT, L"About ZImager");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)file, L"File");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)edit, L"Edit");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)view, L"View");
    AppendMenuW(bar, MF_POPUP, (UINT_PTR)help, L"Help");
    return bar;
}

static HACCEL zi_accelerators(void) {
    ACCEL keys[] = {
        { FCONTROL | FVIRTKEY, 'O', ZI_CMD_OPEN_FILE },
        { FCONTROL | FVIRTKEY, 'S', ZI_CMD_SAVE },
        { FCONTROL | FSHIFT | FVIRTKEY, 'S', ZI_CMD_SAVE_AS },
        { FCONTROL | FVIRTKEY, 'F', ZI_CMD_FOLDER_VIEW },
        { FCONTROL | FVIRTKEY, 'E', ZI_CMD_IMAGE_VIEW },
        { FCONTROL | FVIRTKEY, 'Z', ZI_CMD_UNDO },
        { FCONTROL | FVIRTKEY, 'Y', ZI_CMD_REDO },
        { FCONTROL | FVIRTKEY, 'C', ZI_CMD_COPY },
        { FCONTROL | FVIRTKEY, 'V', ZI_CMD_PASTE }
    };
    return CreateAcceleratorTableW(keys, 9);
}

int zi_run(HINSTANCE instance) {
    WNDCLASSW wc;
    HWND hwnd;
    HACCEL accel;
    MSG msg;
    RECT rc;
    int i;
    UINT dpi;

    ZeroMemory(&g_app, sizeof g_app);
    zi_tone_identity(&g_app.edit);
    g_app.disk_folder = 1;
    g_app.server_folder = 1;
    g_app.tree_width = ZI_SIDEBAR_INIT;
    g_app.library_width = ZI_SIDEBAR_INIT;
    g_app.folder_selected = -1;
    g_app.file_selected = -1;
    g_app.file_anchor = -1;
    g_app.preview_dip = 160;
    g_app.zoom_mag = 1;
    g_app.zoom_min = 0.1;
    g_app.zoom_tool = 1;
    g_app.touch_size = 48;
    wcscpy_s(g_app.zoom_label, 16, L"1.00\u00D7");
    wcscpy_s(g_app.helper_host, 64, ZI_HELPER_HOST);
    wcscpy_s(g_app.helper_line, 192, L"192.168.1.147   Connecting...");
    zi_helper_init();
    zi_servers_init(&g_app);
    for (i = 0; i < ZI_SECTIONS; i++) {
        g_app.section_open[i] = 1;
    }
    g_app.fold_preview = 1;
    g_app.fold_page = 1;
    g_app.fold_date = 1;
    g_app.fold_move = 1;
    g_app.fold_merge = 1;
    g_app.fold_build = 1;

    ZeroMemory(&wc, sizeof wc);
    wc.style = CS_DBLCLKS;
    wc.lpfnWndProc = zi_wndproc;
    wc.hInstance = instance;
    wc.hCursor = LoadCursor(NULL, IDC_ARROW);
    wc.hIcon = LoadIcon(NULL, IDI_APPLICATION);
    wc.lpszClassName = L"ZImager";
    if (!RegisterClassW(&wc)) {
        return 1;
    }
    wc.lpfnWndProc = zi_name_proc;
    wc.lpszClassName = L"ZImagerName";
    wc.style = CS_DBLCLKS;
    if (!RegisterClassW(&wc)) {
        return 1;
    }

    dpi = GetDpiForSystem();
    if (dpi == 0) {
        dpi = 96;
    }
    rc.left = 0;
    rc.top = 0;
    rc.right = MulDiv(1440, (int)dpi, 96);
    rc.bottom = MulDiv(900, (int)dpi, 96);
    AdjustWindowRectExForDpi(&rc, WS_OVERLAPPEDWINDOW, TRUE, 0, dpi);

    hwnd = CreateWindowExW(0, L"ZImager", L"ZImager", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT,
                            rc.right - rc.left, rc.bottom - rc.top,
                            NULL, zi_menu_bar(), instance, NULL);
    if (!hwnd) {
        return 1;
    }
    ShowWindow(hwnd, SW_SHOWNORMAL);
    UpdateWindow(hwnd);
    accel = zi_accelerators();
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        if (!TranslateAcceleratorW(hwnd, accel, &msg)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }
    DestroyAcceleratorTable(accel);
    return (int)msg.wParam;
}

int WINAPI wWinMain(HINSTANCE instance, HINSTANCE previous, PWSTR command, int show) {
    HRESULT hr = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    int code;

    (void)previous;
    (void)command;
    (void)show;
    code = zi_run(instance);
    if (SUCCEEDED(hr)) {
        CoUninitialize();
    }
    return code;
}
