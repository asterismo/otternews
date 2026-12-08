/* offline.c - grupos que se bajan enteros (para leer sin conexión)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "offline.h"
#include "server.h"

static GKeyFile *kf;

static char *
path(void)
{
    char *d = otter_config_dir(), *p = g_build_filename(d, "completos.conf", NULL);
    g_free(d);
    return p;
}

void
offline_load(void)
{
    char *p = path();
    if (kf)
        g_key_file_free(kf);
    kf = g_key_file_new();
    g_key_file_load_from_file(kf, p, G_KEY_FILE_NONE, NULL);
    g_free(p);
}

gboolean
offline_save(GError **err)
{
    char    *p = path(), *d = otter_config_dir(), *data;
    gboolean ok;
    if (!kf)
        offline_load();
    g_key_file_set_comment(kf, NULL, NULL,
        " Grupos de OtterNews que se bajan enteros, para leer sin conexión.", NULL);
    data = g_key_file_to_data(kf, NULL, NULL);
    g_mkdir_with_parents(d, 0700);
    ok = g_file_set_contents(p, data, -1, err);
    g_free(data);
    g_free(d);
    g_free(p);
    return ok;
}

char **
offline_list(const char *sid)
{
    if (!kf)
        offline_load();
    return g_key_file_get_string_list(kf, sid, "grupos", NULL, NULL);
}

gboolean
offline_get(const char *sid, const char *group)
{
    char   **l = offline_list(sid);
    gboolean on = l && g_strv_contains((const char *const *) l, group);
    g_strfreev(l);
    return on;
}

void
offline_set(const char *sid, const char *group, gboolean on)
{
    char     **l = offline_list(sid);
    GPtrArray *a = g_ptr_array_new();
    int        i;

    for (i = 0; l && l[i]; i++)
        if (strcmp(l[i], group))
            g_ptr_array_add(a, l[i]);
    if (on)
        g_ptr_array_add(a, (char *) group);
    if (a->len)
        g_key_file_set_string_list(kf, sid, "grupos", (const char *const *) a->pdata, a->len);
    else
        g_key_file_remove_group(kf, sid, NULL);
    g_ptr_array_free(a, TRUE);
    g_strfreev(l);
}

void
offline_forget_server(const char *sid)
{
    if (!kf)
        offline_load();
    g_key_file_remove_group(kf, sid, NULL);
}
