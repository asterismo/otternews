/* newsrc.h - suscripciones y marcas de leído, en formato .newsrc
 *
 * Un archivo por servidor: ~/.config/otternews/newsrc-<servidor>, con el
 * formato clásico de los lectores de noticias
 *
 *     comp.lang.c: 1-1520,1523
 *     tilde.projects! 1-40
 *
 * (":" suscripto, "!" no), así se puede llevar a otro programa o traer
 * de uno. Se guarda solo, un par de segundos después de cada cambio.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_NEWSRC_H
#define OTTERNEWS_NEWSRC_H

#include <glib.h>

typedef struct _Newsrc Newsrc;

Newsrc    *newsrc_get(const char *server_id);     /* carga si hace falta */
void       newsrc_forget(const char *server_id);  /* al borrar el servidor */
void       newsrc_save_all(void);                 /* al salir */

/* El contenido en formato .newsrc, y sumar el de otro (une suscripciones y
 * marcas de leído) */
char      *newsrc_to_text(Newsrc *nr);
void       newsrc_merge_text(Newsrc *nr, const char *text);

/* Grupos suscriptos, en el orden del archivo (no liberar los nombres) */
GPtrArray *newsrc_subscribed(Newsrc *nr);
gboolean   newsrc_is_subscribed(Newsrc *nr, const char *group);
void       newsrc_set_subscribed(Newsrc *nr, const char *group, gboolean on);

gboolean   newsrc_is_read(Newsrc *nr, const char *group, gint64 num);
void       newsrc_mark(Newsrc *nr, const char *group, gint64 num, gboolean read);
void       newsrc_mark_range(Newsrc *nr, const char *group, gint64 lo, gint64 hi,
                             gboolean read);
/* Cuántos de lo..hi no están leídos */
gint64     newsrc_count_unread(Newsrc *nr, const char *group, gint64 lo, gint64 hi);
/* ¿Hay alguna marca para el grupo? (FALSE = nunca se abrió) */
gboolean   newsrc_has_marks(Newsrc *nr, const char *group);

#endif
