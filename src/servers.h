/* Saved servers, mirror pair, and the 1.9.2 helper install actions. */
#ifndef ZIMAGEWIN_SERVERS_H
#define ZIMAGEWIN_SERVERS_H

#include "app.h"

#define ZI_SERVER_DONE 1
#define ZI_SERVER_RELOAD 2
#define ZI_WM_MIRROR (WM_APP + 12)

int zi_servers_add(ZiApp *app, const wchar_t *unc, const wchar_t *name, const wchar_t *host);
void zi_servers_init(ZiApp *app);
void zi_servers_shutdown(void);
void zi_servers_ensure(ZiApp *app);
void zi_servers_menu(const ZiApp *app, HMENU menu);
/* Returns ZI_SERVER_DONE, plus ZI_SERVER_RELOAD when the open library changed. */
int zi_servers_command(ZiApp *app, int cmd);
int zi_servers_blocks_edit(const ZiApp *app);
void zi_servers_mark_orphans(ZiApp *app);
void zi_servers_after_rename(ZiApp *app, const wchar_t *from_path, const wchar_t *to_path, int folder);
int zi_servers_rescan_page(ZiApp *app);
/* On success, opened receives the photograph on the main server. */
int zi_servers_edit_library(ZiApp *app, int index, wchar_t *opened, size_t cap);
int zi_servers_recover(ZiApp *app, int index);
int zi_servers_discard(ZiApp *app, int index, int all_on_page);

#endif
