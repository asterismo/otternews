/* groupsdlg.h - lista de grupos del servidor: búsqueda y suscripciones
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_GROUPSDLG_H
#define OTTERNEWS_GROUPSDLG_H

#include <gtk/gtk.h>
#include "server.h"

typedef void (*GroupsChangedFunc)(const char *server_id, const char *group,
                                  gboolean subscribed, gpointer data);

/* Una ventana por servidor (si ya está abierta, se trae al frente) */
void groupsdlg_open(GtkWindow *parent, const Server *s, GroupsChangedFunc changed,
                    gpointer data);

#endif
