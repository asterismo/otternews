/* store.h - caché local en ~/.local/share/otternews/<servidor>/
 *
 *   grupos.lista            lista de grupos del servidor, con descripciones
 *   grupos/<grupo>/over     encabezados (líneas OVER tal como llegan)
 *   grupos/<grupo>/rango    primer y último número según el servidor
 *   articulos/xx/<sha1>     artículos completos, por Message-ID
 *
 * Todo se puede borrar: se vuelve a bajar. Las suscripciones y las marcas
 * de leído no están acá sino en ~/.config/otternews/newsrc-<servidor>.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_STORE_H
#define OTTERNEWS_STORE_H

#include <glib.h>

typedef struct {
    char   *name;
    gint64  low, high;
    char    status;     /* 'y', 'm' (moderado), 'n' (solo lectura) */
    char   *desc;
} GroupInfo;

void        group_info_free(GroupInfo *g);

gboolean    store_save_grouplist(const char *sid, GPtrArray *infos);
GPtrArray  *store_load_grouplist(const char *sid);     /* GroupInfo*, por nombre */
gboolean    store_has_grouplist(const char *sid);

/* Encabezados: 'lines' son líneas OVER terminadas en \n */
void        store_append_over(const char *sid, const char *group, const char *lines,
                              gsize len);
GPtrArray  *store_load_over(const char *sid, const char *group);   /* Overview* */
gint64      store_over_max(const char *sid, const char *group);
void        store_expire_over(const char *sid, const char *group, gint64 low);

void        store_set_range(const char *sid, const char *group, gint64 low, gint64 high);
gboolean    store_get_range(const char *sid, const char *group, gint64 *low, gint64 *high);

GBytes     *store_load_article(const char *sid, const char *msgid);
gboolean    store_save_article(const char *sid, const char *msgid, GBytes *data);
gboolean    store_has_article(const char *sid, const char *msgid);

void        store_delete_article(const char *sid, const char *msgid);
/* Borra los encabezados del grupo y sus artículos (para los canales) */
void        store_forget_group(const char *sid, const char *group);
void        store_forget_server(const char *sid);

/* Un archivo propio del grupo, y escribir uno de forma atómica */
char       *store_group_file(const char *sid, const char *group, const char *name);
gboolean    store_write_file(const char *path, const char *data, gsize len);
/* Borra artículos que no se abrieron en 'days' días (en un hilo aparte) */
void        store_cleanup_async(int days);

#endif
