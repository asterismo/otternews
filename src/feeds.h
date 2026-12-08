/* feeds.h - canales RSS/Atom: lista de canales y actualización
 *
 * Los canales están en ~/.config/otternews/feeds.conf. Cada entrada que
 * llega se guarda en la caché como si fuera un artículo de Usenet (con
 * su Message-ID, From, Subject, Date y el cuerpo en HTML o texto), en el
 * «servidor» OTTER_FEEDS_ID y el «grupo» del canal. Así la lista de temas,
 * la vista, la búsqueda, los no leídos y las marcas de leído (newsrc-rss)
 * funcionan igual que con los grupos.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_FEEDS_H
#define OTTERNEWS_FEEDS_H

#include <glib.h>

#define FEEDS_MAX_ITEMS 500     /* entradas que se guardan por canal */

typedef struct {
    char     *id;          /* "canal-1" */
    char     *title;
    char     *url;         /* la dirección del canal (XML) */
    char     *site;        /* la página del sitio, o NULL */
    gboolean  title_auto;  /* el título lo pone el canal (no se renombró) */
} FeedConf;

/* ---- lista (hilo principal) ---- */
GPtrArray  *feeds_get(void);                 /* FeedConf* */
FeedConf   *feeds_find(const char *id);
FeedConf   *feeds_find_url(const char *url);
void        feeds_load(void);
gboolean    feeds_save(GError **err);
FeedConf   *feeds_add(const char *url, const char *title, const char *site);
void        feeds_remove(const char *id);    /* también su caché y sus marcas */
const char *feeds_label(const char *id);     /* el título, o el id */

/* Para el respaldo: un grupo de GKeyFile por canal ("canal-N") */
void        feeds_to_keyfile(GKeyFile *kf);
guint       feeds_merge_keyfile(GKeyFile *kf, guint *updated);

/* ---- red (hilo aparte) ---- */
typedef struct {
    gint64    high;          /* número de la última entrada */
    gint64    added;         /* entradas nuevas */
    gboolean  first_time;
    gboolean  not_modified;  /* el servidor dijo 304 */
    char     *title, *site;  /* lo que dice el canal */
} FeedResult;

gboolean    feeds_fetch(const char *id, const char *url, FeedResult *res, GError **err);
void        feed_result_clear(FeedResult *r);

/* Para agregar un canal: acepta la dirección del canal o la de una página
 * que lo anuncie (<link rel="alternate">). Devuelve la del canal. */
gboolean    feeds_probe(const char *url, char **feed_url, char **title, char **site,
                        guint *items, GError **err);

#endif
