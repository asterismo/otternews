/* threadview.h - el tema abierto: como conversación (por fecha) o como
 * árbol de respuestas, con las citas largas plegadas y la firma atenuada.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_THREADVIEW_H
#define OTTERNEWS_THREADVIEW_H

#include <gtk/gtk.h>
#include "threader.h"
#include "prefs.h"

typedef struct _ThreadView ThreadView;

/* Datos de un mensaje del tema, copiados (el Topic puede desaparecer) */
typedef struct {
    gint64  number;
    char   *msgid;
    char   *subject;
    char   *from;
    char   *author;
    gint64  date;
    char  **refs;
    int     depth;
    char   *parent_author;
    char   *parent_msgid;
    gboolean is_new;
} TvPost;

typedef void (*ThreadReplyFunc)(ThreadView *tv, const TvPost *post, gpointer data);

ThreadView   *threadview_new(void);
GtkWidget    *threadview_widget(ThreadView *tv);
void          threadview_set_reply_func(ThreadView *tv, ThreadReplyFunc func, gpointer data);

/* Muestra un texto de ayuda en lugar de un tema */
void          threadview_clear(ThreadView *tv, const char *message);
/* Abre un tema. 'is_new' dice qué mensajes no estaban leídos (puede ser
 * NULL): se marcan como nuevos y la vista baja hasta el primero. Pide al
 * servidor los cuerpos que no estén en caché. */
void          threadview_show(ThreadView *tv, const char *server_id, const char *group,
                              const Topic *t, GHashTable *is_new);
/* El tema abierto cambió (llegaron respuestas): se rehace sin perder el
 * lugar. 'is_new' como en threadview_show. */
void          threadview_update(ThreadView *tv, const Topic *t, GHashTable *is_new);
const char   *threadview_root(ThreadView *tv);      /* root_id del tema, o NULL */
const char   *threadview_server(ThreadView *tv);
void          threadview_set_mode(ThreadView *tv, ViewMode mode);
void          threadview_set_expand_quotes(ThreadView *tv, gboolean on);
void          threadview_set_monospace(ThreadView *tv, gboolean on);

/* Llegó (o falló) un artículo del servidor */
void          threadview_article_event(ThreadView *tv, const char *server_id,
                                       const char *msgid, gboolean ok, const char *error);

/* El mensaje al que apunta «Responder»: el último en el que se hizo clic,
 * o el último del tema. NULL si no hay tema. */
const TvPost *threadview_current(ThreadView *tv);
/* Cuerpo ya decodificado de un mensaje del tema (o NULL si no llegó) */
const char   *threadview_body(ThreadView *tv, const char *msgid);
/* Encabezado crudo de un mensaje del tema ya bajado (o NULL) */
const char   *threadview_header(ThreadView *tv, const char *msgid, const char *name);

/* Buscar en el tema abierto, como en un navegador: se resaltan todas las
 * coincidencias (sin importar mayúsculas ni tildes; las citas plegadas que
 * tienen alguna se despliegan) y se puede ir de una a otra. Lo buscado
 * sigue valiendo al abrir otro tema, que se abre en la primera. NULL o ""
 * deja de buscar. La función avisa cada vez que cambian: 'cur' empieza en
 * 0 (-1 = ninguna marcada) y 'total' puede ser 0. */
typedef void (*ThreadFindFunc)(ThreadView *tv, int cur, int total, gpointer data);
void          threadview_set_find_func(ThreadView *tv, ThreadFindFunc func, gpointer data);
void          threadview_find(ThreadView *tv, const char *query);
void          threadview_find_step(ThreadView *tv, int dir);   /* +1 / -1 */

/* Abre una dirección en el navegador (gtk_show_uri, o xdg-open/exo-open) */
gboolean      otter_open_uri(GtkWidget *parent, const char *uri, GError **err);

/* "hoy 21:40", "ayer 09:12", "12 dic 21:40", "3 mar 2024" */
char         *otter_short_date(gint64 t);

#endif
