/* serverdlg.h - servidores: lista, alta y edición (con «Probar conexión»)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_SERVERDLG_H
#define OTTERNEWS_SERVERDLG_H

#include <gtk/gtk.h>
#include "server.h"

/* Se llama después de agregar, editar o quitar un servidor. 'removed_id'
 * es el id del que se quitó (o NULL). */
typedef void (*ServersChangedFunc)(const char *removed_id, gpointer data);

void      serverdlg_list(GtkWindow *parent, ServersChangedFunc changed, gpointer data);
/* Pide los datos de un servidor nuevo; si se acepta lo agrega y lo guarda */
Server   *serverdlg_add(GtkWindow *parent);
/* Edita 's' en el lugar y guarda. TRUE si se aceptó. */
gboolean  serverdlg_edit(GtkWindow *parent, Server *s);

#endif
