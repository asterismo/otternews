/* feeddlg.h - diálogos de los canales RSS: agregar, renombrar, OPML
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_FEEDDLG_H
#define OTTERNEWS_FEEDDLG_H

#include <gtk/gtk.h>
#include "feeds.h"

/* Pide la dirección, busca el canal y lo agrega (y guarda la lista).
 * Devuelve el canal nuevo, o NULL si se canceló. */
FeedConf *feeddlg_add(GtkWindow *parent);
/* Cambia el nombre que se muestra; vacío = el que diga el canal */
gboolean  feeddlg_rename(GtkWindow *parent, FeedConf *f);
/* Pregunta antes de quitar un canal (y su caché) */
gboolean  feeddlg_confirm_remove(GtkWindow *parent, FeedConf *f);
/* Importa canales de un archivo OPML; devuelve cuántos se agregaron, o -1 */
int       feeddlg_import_opml(GtkWindow *parent);
void      feeddlg_export_opml(GtkWindow *parent);

#endif
