/* backup.c - exportar e importar la configuración (respaldo)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "backup.h"
#include "server.h"
#include "newsrc.h"
#include "prefs.h"
#include "feeds.h"
#include "offline.h"
#include "otternews.h"
#include "i18n.h"

#define BACKUP_ERROR (g_quark_from_static_string("otternews-respaldo"))
#define PREF_PREFIX  "pref-"
#define NEWSRC_PREFIX "newsrc:"

gboolean
backup_export(const char *path, gboolean with_passwords, GError **err)
{
    GKeyFile  *kf = g_key_file_new();
    GPtrArray *a = servers_get();
    GDateTime *now = g_date_time_new_now_local();
    char      *date = g_date_time_format(now, "%Y-%m-%d %H:%M");
    char      *data;
    gboolean   ok;
    guint      i;

    g_key_file_set_comment(kf, NULL, NULL,
        _(" OtterNews settings backup: servers, identities,\n "
          "subscriptions, read marks and preferences. Restore it with\n "
          "File → Import Settings."), NULL);
    g_key_file_set_string(kf, "otternews", "version", OTTER_VERSION);
    g_key_file_set_string(kf, "otternews", "fecha", date);
    g_key_file_set_boolean(kf, "otternews", "contrasenas", with_passwords);
    g_free(date);
    g_date_time_unref(now);

    newsrc_save_all();
    for (i = 0; i < a->len; i++) {
        Server *s = a->pdata[i];
        char   *nrg = g_strconcat(NEWSRC_PREFIX, s->id, NULL);
        char   *text = newsrc_to_text(newsrc_get(s->id));
        server_to_keyfile(s, kf, s->id);
        if (with_passwords && s->password && *s->password)
            g_key_file_set_string(kf, s->id, "contrasena", s->password);
        g_key_file_set_string(kf, nrg, "contenido", text);
        {
            char **full = offline_list(s->id);
            if (full)
                g_key_file_set_string_list(kf, nrg, "completos", (const char *const *) full,
                                           g_strv_length(full));
            g_strfreev(full);
        }
        g_free(text);
        g_free(nrg);
    }
    /* los canales van sin sus marcas de leído: los números de las entradas
     * son de esta caché y en otra instalación serían otros */
    feeds_to_keyfile(kf);
    prefs_to_keyfile(kf, PREF_PREFIX, FALSE);

    data = g_key_file_to_data(kf, NULL, NULL);
    ok = otter_write_private(path, data, err);
    memset(data, 0, strlen(data));
    g_free(data);
    g_key_file_free(kf);
    return ok;
}

static GKeyFile *
load(const char *path, GError **err)
{
    GKeyFile *kf = g_key_file_new();
    if (!g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, err)) {
        g_key_file_free(kf);
        return NULL;
    }
    if (!g_key_file_has_group(kf, "otternews")) {
        g_set_error(err, BACKUP_ERROR, 1, _("The file is not an OtterNews backup."));
        g_key_file_free(kf);
        return NULL;
    }
    return kf;
}

gboolean
backup_peek(const char *path, BackupInfo *info, GError **err)
{
    GKeyFile *kf = load(path, err);
    char    **groups;
    int       i;

    memset(info, 0, sizeof *info);
    if (!kf)
        return FALSE;
    groups = g_key_file_get_groups(kf, NULL);
    for (i = 0; groups[i]; i++)
        if (g_str_has_prefix(groups[i], "servidor-"))
            info->servers++;
        else if (g_str_has_prefix(groups[i], "canal-"))
            info->feeds++;
    g_strfreev(groups);
    info->passwords = g_key_file_get_boolean(kf, "otternews", "contrasenas", NULL);
    info->date = g_key_file_get_string(kf, "otternews", "fecha", NULL);
    info->version = g_key_file_get_string(kf, "otternews", "version", NULL);
    g_key_file_free(kf);
    return TRUE;
}

void
backup_info_clear(BackupInfo *info)
{
    g_free(info->date);
    g_free(info->version);
    memset(info, 0, sizeof *info);
}

static Server *
find_same(const Server *n)
{
    GPtrArray *a = servers_get();
    guint      i;
    for (i = 0; i < a->len; i++) {
        Server *s = a->pdata[i];
        if (s->host && n->host && !g_ascii_strcasecmp(s->host, n->host) &&
            s->port == n->port &&
            !g_strcmp0(s->user ? s->user : "", n->user ? n->user : ""))
            return s;
    }
    return NULL;
}

static void
replace_str(char **dst, const char *src)
{
    g_free(*dst);
    *dst = g_strdup(src);
}

gboolean
backup_import(const char *path, gboolean with_prefs, guint *added, guint *updated,
              GError **err)
{
    GKeyFile *kf = load(path, err);
    char    **groups;
    int       i;

    *added = *updated = 0;
    if (!kf)
        return FALSE;
    groups = g_key_file_get_groups(kf, NULL);
    for (i = 0; groups[i]; i++) {
        const char *g = groups[i];
        Server     *n, *s;
        char       *pw, *nrg, *text;

        if (!g_str_has_prefix(g, "servidor-"))
            continue;
        n = server_from_keyfile(kf, g);
        if (!n->host || !*n->host) {
            server_free(n);
            continue;
        }
        pw = g_key_file_get_string(kf, g, "contrasena", NULL);
        s = find_same(n);
        if (s) {
            replace_str(&s->name, n->name);
            s->security = n->security;
            s->remember_password = n->remember_password;
            if (n->tls_fpr)
                replace_str(&s->tls_fpr, n->tls_fpr);
            replace_str(&s->fullname, n->fullname);
            replace_str(&s->email, n->email);
            replace_str(&s->organization, n->organization);
            replace_str(&s->signature, n->signature);
            if (pw && *pw) {
                if (s->password)
                    memset(s->password, 0, strlen(s->password));
                replace_str(&s->password, pw);
            }
            server_free(n);
            (*updated)++;
        } else {
            n->password = pw && *pw ? g_strdup(pw) : NULL;
            servers_add(n);           /* le da un id nuevo */
            s = n;
            (*added)++;
        }
        if (pw) {
            memset(pw, 0, strlen(pw));
            g_free(pw);
        }
        nrg = g_strconcat(NEWSRC_PREFIX, g, NULL);
        text = g_key_file_get_string(kf, nrg, "contenido", NULL);
        if (text)
            newsrc_merge_text(newsrc_get(s->id), text);
        {
            char **full = g_key_file_get_string_list(kf, nrg, "completos", NULL, NULL);
            int    k;
            for (k = 0; full && full[k]; k++)
                offline_set(s->id, full[k], TRUE);
            g_strfreev(full);
        }
        g_free(text);
        g_free(nrg);
    }
    g_strfreev(groups);

    {
        guint fu = 0, fa = feeds_merge_keyfile(kf, &fu);
        *added += fa;
        *updated += fu;
        if (fa || fu)
            feeds_save(NULL);
    }
    if (with_prefs) {
        prefs_from_keyfile(kf, PREF_PREFIX, FALSE);
        prefs_save();
    }
    g_key_file_free(kf);
    newsrc_save_all();
    offline_save(NULL);
    return servers_save(err);
}
