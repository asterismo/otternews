/* searchdlg.h - buscar en todos los grupos y canales
 *
 * Busca en lo que ya está en la caché (encabezados y mensajes bajados, y
 * todas las entradas de los canales), en un hilo aparte, y muestra los
 * temas que coinciden. Con doble clic se abre el tema en la ventana
 * principal con las coincidencias resaltadas.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_SEARCHDLG_H
#define OTTERNEWS_SEARCHDLG_H

#include <gtk/gtk.h>

typedef enum { SEARCH_SUBJECT, SEARCH_AUTHOR, SEARCH_TEXT } SearchField;

/* Abrir un resultado: el servidor (o OTTER_FEEDS_ID), el grupo (o el id
 * del canal), la raíz del tema y lo que se buscó */
typedef void (*SearchOpenFunc)(const char *server, const char *group, const char *root,
                               const char *query, gpointer data);

/* Abre la ventana (una sola; si ya está, la trae adelante). 'initial'
 * puede ser NULL. */
void searchdlg_show(GtkWindow *parent, const char *initial, SearchOpenFunc func,
                    gpointer data);

#endif
