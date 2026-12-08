/* prefs.c - preferencias en ~/.config/otternews/otternews.conf
 *
 * Copyright (C) 2026 Sculptor Astro Soft
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include "prefs.h"

Prefs prefs;

static char *
conf_path(void)
{
    return g_build_filename(g_get_user_config_dir(), "otternews", "otternews.conf", NULL);
}

static int
get_int(GKeyFile *kf, const char *g, const char *key, int def)
{
    GError *err = NULL;
    int     v = g_key_file_get_integer(kf, g, key, &err);
    if (err) {
        g_error_free(err);
        return def;
    }
    return v;
}

void
prefs_load(void)
{
    GKeyFile *kf = g_key_file_new();
    char     *path = conf_path();

    g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL);
    prefs.win_w            = CLAMP(get_int(kf, "ventana", "ancho", 1100), 400, 8000);
    prefs.win_h            = CLAMP(get_int(kf, "ventana", "alto", 720), 300, 8000);
    prefs.maximized        = get_int(kf, "ventana", "maximizada", 0) != 0;
    prefs.pane_groups      = CLAMP(get_int(kf, "ventana", "panel_grupos", 220), 80, 2000);
    prefs.pane_topics      = CLAMP(get_int(kf, "ventana", "panel_temas", 420), 120, 4000);
    prefs.view             = get_int(kf, "vista", "modo", VIEW_CONVERSATION) == VIEW_TREE
                             ? VIEW_TREE : VIEW_CONVERSATION;
    prefs.unread_only      = get_int(kf, "vista", "solo_no_leidos", 0) != 0;
    prefs.expand_quotes    = get_int(kf, "vista", "citas_desplegadas", 0) != 0;
    prefs.monospace        = get_int(kf, "vista", "ancho_fijo", 0) != 0;
    prefs.search_field     = CLAMP(get_int(kf, "vista", "buscar_en", 0), 0, 2);
    prefs.initial_articles = CLAMP(get_int(kf, "red", "articulos_iniciales", 300), 10, 100000);
    prefs.refresh_minutes  = CLAMP(get_int(kf, "red", "actualizar_minutos", 10), 0, 1440);
    prefs.cache_days       = CLAMP(get_int(kf, "red", "dias_cache", 90), 0, 3650);
    prefs.wrap_compose     = get_int(kf, "redactar", "ajustar_lineas", 1) != 0;
    g_free(prefs.last_server);
    g_free(prefs.last_group);
    prefs.last_server = g_key_file_get_string(kf, "ultimo", "servidor", NULL);
    prefs.last_group = g_key_file_get_string(kf, "ultimo", "grupo", NULL);
    g_key_file_free(kf);
    g_free(path);
}

void
prefs_save(void)
{
    GKeyFile *kf = g_key_file_new();
    char     *path = conf_path(), *dir = g_path_get_dirname(path), *data;
    gsize     len;

    g_key_file_set_integer(kf, "ventana", "ancho", prefs.win_w);
    g_key_file_set_integer(kf, "ventana", "alto", prefs.win_h);
    g_key_file_set_integer(kf, "ventana", "maximizada", prefs.maximized);
    g_key_file_set_integer(kf, "ventana", "panel_grupos", prefs.pane_groups);
    g_key_file_set_integer(kf, "ventana", "panel_temas", prefs.pane_topics);
    g_key_file_set_integer(kf, "vista", "modo", prefs.view);
    g_key_file_set_integer(kf, "vista", "solo_no_leidos", prefs.unread_only);
    g_key_file_set_integer(kf, "vista", "citas_desplegadas", prefs.expand_quotes);
    g_key_file_set_integer(kf, "vista", "ancho_fijo", prefs.monospace);
    g_key_file_set_integer(kf, "vista", "buscar_en", prefs.search_field);
    g_key_file_set_integer(kf, "red", "articulos_iniciales", prefs.initial_articles);
    g_key_file_set_integer(kf, "red", "actualizar_minutos", prefs.refresh_minutes);
    g_key_file_set_integer(kf, "red", "dias_cache", prefs.cache_days);
    g_key_file_set_integer(kf, "redactar", "ajustar_lineas", prefs.wrap_compose);
    if (prefs.last_server)
        g_key_file_set_string(kf, "ultimo", "servidor", prefs.last_server);
    if (prefs.last_group)
        g_key_file_set_string(kf, "ultimo", "grupo", prefs.last_group);

    data = g_key_file_to_data(kf, &len, NULL);
    g_mkdir_with_parents(dir, 0700);
    g_file_set_contents(path, data, len, NULL);
    g_free(data);
    g_free(dir);
    g_free(path);
    g_key_file_free(kf);
}
