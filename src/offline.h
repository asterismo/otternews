/* offline.h - grupos que se bajan enteros (para leer sin conexión)
 *
 * La lista está en ~/.config/otternews/completos.conf: un grupo de
 * GKeyFile por servidor, con la lista de sus grupos.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_OFFLINE_H
#define OTTERNEWS_OFFLINE_H

#include <glib.h>

void      offline_load(void);
gboolean  offline_save(GError **err);
gboolean  offline_get(const char *server_id, const char *group);
void      offline_set(const char *server_id, const char *group, gboolean on);
/* Para el respaldo: la lista de un servidor, o NULL si no tiene (g_strfreev) */
char    **offline_list(const char *server_id);
void      offline_forget_server(const char *server_id);

#endif
