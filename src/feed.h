/* feed.h - canales RSS 2.0, RSS 1.0 (RDF) y Atom, con libxml2
 *
 * También busca el canal en una página HTML (<link rel="alternate">) y lee
 * y escribe listas de canales OPML.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_FEED_H
#define OTTERNEWS_FEED_H

#include <glib.h>

typedef struct {
    char     *guid;          /* identificador estable de la entrada */
    char     *title;         /* texto plano */
    char     *link;          /* dirección absoluta, o NULL */
    char     *author;        /* o NULL */
    char     *content;       /* cuerpo: HTML o texto */
    gboolean  html;
    gint64    date;          /* segundos Unix, 0 si no tiene */
} FeedItem;

typedef struct {
    char      *title;
    char      *link;         /* el sitio */
    GPtrArray *items;        /* FeedItem*, en el orden del canal */
} Feed;

/* NULL (sin error) si el documento no es un canal: puede ser una página */
Feed      *feed_parse(const char *data, gsize len, const char *base_url, GError **err);
void       feed_free(Feed *f);

/* Dirección del canal anunciado en una página HTML, o NULL */
char      *feed_discover(const char *html, gsize len, const char *base_url);

typedef struct {
    char *title, *url, *site;
} OpmlEntry;

GPtrArray *opml_parse(const char *data, gsize len, GError **err);   /* OpmlEntry* */
char      *opml_write(GPtrArray *entries, const char *title);
void       opml_entry_free(OpmlEntry *e);

#endif
