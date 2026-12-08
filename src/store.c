/* store.c - caché local de grupos, encabezados y artículos
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <utime.h>
#include <glib/gstdio.h>
#include "store.h"
#include "server.h"
#include "mime.h"
#include "otternews.h"
#include "i18n.h"

static char *
server_dir(const char *sid)
{
    char *d = otter_data_dir(), *p = g_build_filename(d, sid, NULL);
    g_free(d);
    return p;
}

char *
store_group_file(const char *sid, const char *group, const char *name)
{
    char *sd = server_dir(sid);
    char *esc = g_uri_escape_string(group, NULL, FALSE);
    char *p = g_build_filename(sd, "grupos", esc, name, NULL);
    g_free(sd);
    g_free(esc);
    return p;
}

static void
ensure_parent(const char *path)
{
    char *d = g_path_get_dirname(path);
    g_mkdir_with_parents(d, 0700);
    g_free(d);
}

gboolean
store_write_file(const char *path, const char *data, gsize len)
{
    char    *tmp = g_strconcat(path, ".nuevo", NULL);
    gboolean ok;
    ensure_parent(path);
    ok = g_file_set_contents(tmp, data, len, NULL) && g_rename(tmp, path) == 0;
    if (!ok)
        g_unlink(tmp);
    g_free(tmp);
    return ok;
}

/* ---------- lista de grupos ---------- */

void
group_info_free(GroupInfo *g)
{
    if (!g)
        return;
    g_free(g->name);
    g_free(g->desc);
    g_free(g);
}

static char *
grouplist_path(const char *sid)
{
    char *sd = server_dir(sid), *p = g_build_filename(sd, "grupos.lista", NULL);
    g_free(sd);
    return p;
}

gboolean
store_save_grouplist(const char *sid, GPtrArray *infos)
{
    GString *s = g_string_sized_new(infos->len * 64);
    char    *path = grouplist_path(sid);
    gboolean ok;
    guint    i;

    for (i = 0; i < infos->len; i++) {
        GroupInfo *g = infos->pdata[i];
        char      *d = g_strdup(g->desc ? g->desc : "");
        g_strdelimit(d, "\t\r\n", ' ');
        g_string_append_printf(s, "%s\t%" G_GINT64_FORMAT "\t%" G_GINT64_FORMAT "\t%c\t%s\n",
                               g->name, g->low, g->high, g->status ? g->status : 'y', d);
        g_free(d);
    }
    ok = store_write_file(path, s->str, s->len);
    g_string_free(s, TRUE);
    g_free(path);
    return ok;
}

static gint
cmp_groups(gconstpointer a, gconstpointer b)
{
    return strcmp((*(GroupInfo **) a)->name, (*(GroupInfo **) b)->name);
}

GPtrArray *
store_load_grouplist(const char *sid)
{
    GPtrArray *v = g_ptr_array_new_with_free_func((GDestroyNotify) group_info_free);
    char      *path = grouplist_path(sid), *data = NULL, *p, *nl;

    if (g_file_get_contents(path, &data, NULL, NULL)) {
        for (p = data; *p; p = nl + 1) {
            char **f;
            nl = strchr(p, '\n');
            if (!nl)
                break;
            *nl = '\0';
            f = g_strsplit(p, "\t", 5);
            if (g_strv_length(f) >= 4) {
                GroupInfo *g = g_new0(GroupInfo, 1);
                g->name = g_strdup(f[0]);
                g->low = g_ascii_strtoll(f[1], NULL, 10);
                g->high = g_ascii_strtoll(f[2], NULL, 10);
                g->status = f[3][0] ? f[3][0] : 'y';
                g->desc = g_strdup(f[4] ? f[4] : "");
                g_ptr_array_add(v, g);
            }
            g_strfreev(f);
        }
        g_free(data);
    }
    g_ptr_array_sort(v, cmp_groups);
    g_free(path);
    return v;
}

gboolean
store_has_grouplist(const char *sid)
{
    char    *path = grouplist_path(sid);
    gboolean r = g_file_test(path, G_FILE_TEST_EXISTS);
    g_free(path);
    return r;
}

/* ---------- encabezados ---------- */

void
store_append_over(const char *sid, const char *group, const char *lines, gsize len)
{
    char *path = store_group_file(sid, group, "over");
    int   fd;

    ensure_parent(path);
    fd = g_open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        /* una sola escritura: quien lea a la vez ve líneas enteras o nada */
        if (write(fd, lines, len) != (gssize) len)
            g_warning(_("Could not write %s: %s"), path, g_strerror(errno));
        close(fd);
    }
    g_free(path);
}

GPtrArray *
store_load_over(const char *sid, const char *group)
{
    GPtrArray  *v = g_ptr_array_new_with_free_func((GDestroyNotify) overview_free);
    GHashTable *seen = g_hash_table_new(g_int64_hash, g_int64_equal);
    char       *path = store_group_file(sid, group, "over"), *data = NULL;
    gsize       len = 0;

    if (g_file_get_contents(path, &data, &len, NULL)) {
        char *p = data, *end = data + len;
        while (p < end) {
            char *nl = memchr(p, '\n', end - p);
            Overview *o;
            if (!nl)
                break;     /* línea incompleta: se está escribiendo */
            o = overview_parse(p, nl - p);
            if (o && !g_hash_table_contains(seen, &o->number)) {
                g_hash_table_add(seen, &o->number);
                g_ptr_array_add(v, o);
            } else {
                overview_free(o);
            }
            p = nl + 1;
        }
        g_free(data);
    }
    g_hash_table_destroy(seen);
    g_free(path);
    return v;
}

gint64
store_over_max(const char *sid, const char *group)
{
    char   *path = store_group_file(sid, group, "over"), *data = NULL, *p;
    gsize   len = 0;
    gint64  max = 0;

    if (g_file_get_contents(path, &data, &len, NULL)) {
        for (p = data; p && p < data + len; ) {
            gint64 n = g_ascii_strtoll(p, NULL, 10);
            char  *nl = memchr(p, '\n', data + len - p);
            if (!nl)
                break;
            if (n > max)
                max = n;
            p = nl + 1;
        }
        g_free(data);
    }
    g_free(path);
    return max;
}

void
store_expire_over(const char *sid, const char *group, gint64 low)
{
    char    *path = store_group_file(sid, group, "over"), *data = NULL, *p;
    gsize    len = 0;
    GString *out;
    gboolean dropped = FALSE;

    if (low <= 1 || !g_file_get_contents(path, &data, &len, NULL)) {
        g_free(path);
        return;
    }
    out = g_string_sized_new(len);
    for (p = data; p < data + len; ) {
        char  *nl = memchr(p, '\n', data + len - p);
        gint64 n;
        if (!nl)
            break;
        n = g_ascii_strtoll(p, NULL, 10);
        if (n >= low)
            g_string_append_len(out, p, nl - p + 1);
        else
            dropped = TRUE;
        p = nl + 1;
    }
    if (dropped)
        store_write_file(path, out->str, out->len);
    g_string_free(out, TRUE);
    g_free(data);
    g_free(path);
}

void
store_set_range(const char *sid, const char *group, gint64 low, gint64 high)
{
    char *path = store_group_file(sid, group, "rango");
    char *s = g_strdup_printf("%" G_GINT64_FORMAT " %" G_GINT64_FORMAT "\n", low, high);
    store_write_file(path, s, strlen(s));
    g_free(s);
    g_free(path);
}

gboolean
store_get_range(const char *sid, const char *group, gint64 *low, gint64 *high)
{
    char    *path = store_group_file(sid, group, "rango"), *data = NULL, *e;
    gboolean ok = FALSE;

    if (g_file_get_contents(path, &data, NULL, NULL)) {
        *low = g_ascii_strtoll(data, &e, 10);
        *high = g_ascii_strtoll(e, NULL, 10);
        ok = TRUE;
        g_free(data);
    }
    g_free(path);
    return ok;
}

/* ---------- artículos ---------- */

static char *
article_path(const char *sid, const char *msgid)
{
    char *sum = g_compute_checksum_for_string(G_CHECKSUM_SHA1, msgid, -1);
    char *sd = server_dir(sid);
    char  sub[3] = { sum[0], sum[1], 0 };
    char *p = g_build_filename(sd, "articulos", sub, sum, NULL);
    g_free(sum);
    g_free(sd);
    return p;
}

GBytes *
store_load_article(const char *sid, const char *msgid)
{
    char  *path = article_path(sid, msgid), *data = NULL;
    gsize  len = 0;
    GBytes *b = NULL;

    if (g_file_get_contents(path, &data, &len, NULL)) {
        b = g_bytes_new_take(data, len);
        g_utime(path, NULL);    /* se usó: que no lo borre la limpieza */
    }
    g_free(path);
    return b;
}

gboolean
store_save_article(const char *sid, const char *msgid, GBytes *data)
{
    char    *path = article_path(sid, msgid);
    gsize    len;
    const char *d = g_bytes_get_data(data, &len);
    gboolean ok = store_write_file(path, d, len);
    g_free(path);
    return ok;
}

gboolean
store_has_article(const char *sid, const char *msgid)
{
    char    *path = article_path(sid, msgid);
    gboolean r = g_file_test(path, G_FILE_TEST_EXISTS);
    g_free(path);
    return r;
}

/* ---------- limpieza ---------- */

static void
remove_tree(const char *path)
{
    GDir       *d = g_dir_open(path, 0, NULL);
    const char *e;

    while (d && (e = g_dir_read_name(d))) {
        char *f = g_build_filename(path, e, NULL);
        if (g_file_test(f, G_FILE_TEST_IS_DIR) && !g_file_test(f, G_FILE_TEST_IS_SYMLINK))
            remove_tree(f);
        else
            g_unlink(f);
        g_free(f);
    }
    if (d)
        g_dir_close(d);
    g_rmdir(path);
}

void
store_delete_article(const char *sid, const char *msgid)
{
    char *path = article_path(sid, msgid);
    g_unlink(path);
    g_free(path);
}

void
store_forget_group(const char *sid, const char *group)
{
    GPtrArray *ov = store_load_over(sid, group);
    char      *dir = store_group_file(sid, group, "");
    guint      i;
    for (i = 0; i < ov->len; i++)
        store_delete_article(sid, ((Overview *) ov->pdata[i])->msgid);
    g_ptr_array_free(ov, TRUE);
    remove_tree(dir);
    g_free(dir);
}

void
store_forget_server(const char *sid)
{
    char *sd;
    if (!sid || !*sid || strchr(sid, '/') || !strcmp(sid, "..") || !strcmp(sid, "."))
        return;
    sd = server_dir(sid);
    remove_tree(sd);
    g_free(sd);
}

static gpointer
cleanup_thread(gpointer data)
{
    int         days = GPOINTER_TO_INT(data);
    gint64      limit = g_get_real_time() / G_USEC_PER_SEC - (gint64) days * 86400;
    char       *base = otter_data_dir();
    GDir       *d = g_dir_open(base, 0, NULL);
    const char *srv;

    while (d && (srv = g_dir_read_name(d))) {
        char       *ad;
        /* las entradas de los canales no se vuelven a bajar: no se borran
         * (se acotan por cantidad, al actualizar cada canal) */
        if (!strcmp(srv, OTTER_FEEDS_ID))
            continue;
        ad = g_build_filename(base, srv, "articulos", NULL);
        GDir       *d2 = g_dir_open(ad, 0, NULL);
        const char *sub;
        while (d2 && (sub = g_dir_read_name(d2))) {
            char       *sd = g_build_filename(ad, sub, NULL);
            GDir       *d3 = g_dir_open(sd, 0, NULL);
            const char *f;
            while (d3 && (f = g_dir_read_name(d3))) {
                char     *fp = g_build_filename(sd, f, NULL);
                GStatBuf  st;
                if (g_stat(fp, &st) == 0 && st.st_mtime < limit)
                    g_unlink(fp);
                g_free(fp);
            }
            if (d3)
                g_dir_close(d3);
            g_rmdir(sd);     /* solo si quedó vacía */
            g_free(sd);
        }
        if (d2)
            g_dir_close(d2);
        g_free(ad);
    }
    if (d)
        g_dir_close(d);
    g_free(base);
    return NULL;
}

void
store_cleanup_async(int days)
{
    if (days > 0)
        g_thread_unref(g_thread_new("otternews-limpieza", cleanup_thread,
                                    GINT_TO_POINTER(days)));
}
