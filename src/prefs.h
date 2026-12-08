/* prefs.h - preferencias en ~/.config/otternews/otternews.conf
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_PREFS_H
#define OTTERNEWS_PREFS_H

#include <glib.h>

typedef enum { VIEW_CONVERSATION = 0, VIEW_TREE } ViewMode;

typedef struct {
    int       win_w, win_h;
    gboolean  maximized;
    int       pane_groups;       /* ancho del panel de servidores y grupos */
    int       pane_topics;       /* ancho del panel de temas */
    ViewMode  view;
    gboolean  unread_only;       /* solo temas con no leídos */
    gboolean  expand_quotes;     /* citas largas siempre desplegadas */
    gboolean  monospace;         /* cuerpo en letra de ancho fijo */
    int       initial_articles;  /* la primera vez que se abre un grupo */
    int       refresh_minutes;   /* 0 = no actualizar solo */
    int       cache_days;        /* artículos sin abrir que se borran */
    gboolean  wrap_compose;      /* ajustar a 72 columnas al publicar */
    int       search_field;      /* 0 asunto, 1 autor, 2 texto */
    int       global_search_field; /* lo mismo, en «Buscar en todos» */
    char     *last_server;
    char     *last_group;
} Prefs;

extern Prefs prefs;

void prefs_load(void);
void prefs_save(void);
/* Para el respaldo: los grupos van con 'prefix' adelante ("vista" →
 * "pref-vista"). 'window': también tamaño de ventana y divisores. */
void prefs_from_keyfile(GKeyFile *kf, const char *prefix, gboolean window);
void prefs_to_keyfile(GKeyFile *kf, const char *prefix, gboolean window);

#endif
