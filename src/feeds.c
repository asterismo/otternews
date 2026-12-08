/* feeds.c - canales RSS/Atom: lista de canales y actualización
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include "feeds.h"
#include "feed.h"
#include "http.h"
#include "mime.h"
#include "newsrc.h"
#include "server.h"
#include "store.h"
#include "otternews.h"
#include "i18n.h"

#define FEEDS_ERROR (g_quark_from_static_string("otternews-canales"))

static GPtrArray *feeds;

/* ====================================================================
 * Lista de canales
 * ==================================================================== */

static void
conf_free(FeedConf *f)
{
    g_free(f->id);
    g_free(f->title);
    g_free(f->url);
    g_free(f->site);
    g_free(f);
}

GPtrArray *
feeds_get(void)
{
    if (!feeds)
        feeds = g_ptr_array_new_with_free_func((GDestroyNotify) conf_free);
    return feeds;
}

FeedConf *
feeds_find(const char *id)
{
    GPtrArray *a = feeds_get();
    guint      i;
    for (i = 0; id && i < a->len; i++)
        if (!strcmp(((FeedConf *) a->pdata[i])->id, id))
            return a->pdata[i];
    return NULL;
}

FeedConf *
feeds_find_url(const char *url)
{
    GPtrArray *a = feeds_get();
    guint      i;
    for (i = 0; url && i < a->len; i++)
        if (!g_ascii_strcasecmp(((FeedConf *) a->pdata[i])->url, url))
            return a->pdata[i];
    return NULL;
}

const char *
feeds_label(const char *id)
{
    FeedConf *f = feeds_find(id);
    return f && f->title && *f->title ? f->title : id;
}

static char *
conf_path(void)
{
    char *d = otter_config_dir(), *p = g_build_filename(d, "feeds.conf", NULL);
    g_free(d);
    return p;
}

static FeedConf *
conf_from_keyfile(GKeyFile *kf, const char *g)
{
    FeedConf *f = g_new0(FeedConf, 1);
    GError   *e = NULL;
    f->url = g_key_file_get_string(kf, g, "direccion", NULL);
    f->title = g_key_file_get_string(kf, g, "titulo", NULL);
    f->site = g_key_file_get_string(kf, g, "sitio", NULL);
    f->title_auto = g_key_file_get_boolean(kf, g, "titulo_automatico", &e);
    if (e) {
        f->title_auto = TRUE;
        g_error_free(e);
    }
    if (f->site && !*f->site) {
        g_free(f->site);
        f->site = NULL;
    }
    return f;
}

static void
conf_to_keyfile(const FeedConf *f, GKeyFile *kf, const char *g)
{
    g_key_file_set_string(kf, g, "titulo", f->title ? f->title : "");
    g_key_file_set_string(kf, g, "direccion", f->url);
    g_key_file_set_string(kf, g, "sitio", f->site ? f->site : "");
    g_key_file_set_boolean(kf, g, "titulo_automatico", f->title_auto);
}

void
feeds_load(void)
{
    GKeyFile *kf = g_key_file_new();
    char     *path = conf_path(), **groups;
    int       i;

    g_ptr_array_set_size(feeds_get(), 0);
    if (g_key_file_load_from_file(kf, path, G_KEY_FILE_NONE, NULL)) {
        groups = g_key_file_get_groups(kf, NULL);
        for (i = 0; groups[i]; i++) {
            FeedConf *f;
            if (!g_str_has_prefix(groups[i], "canal-"))
                continue;
            f = conf_from_keyfile(kf, groups[i]);
            if (!f->url || !*f->url) {
                conf_free(f);
                continue;
            }
            f->id = g_strdup(groups[i]);
            g_ptr_array_add(feeds, f);
        }
        g_strfreev(groups);
    }
    g_key_file_free(kf);
    g_free(path);
}

gboolean
feeds_save(GError **err)
{
    GKeyFile  *kf = g_key_file_new();
    GPtrArray *a = feeds_get();
    char      *path = conf_path(), *dir = otter_config_dir(), *data;
    gboolean   ok;
    guint      i;

    g_key_file_set_comment(kf, NULL, NULL,
        _(" OtterNews RSS/Atom feeds. The read marks are in newsrc-rss\n "
          "and the entries in ~/.local/share/otternews/rss/."), NULL);
    for (i = 0; i < a->len; i++)
        conf_to_keyfile(a->pdata[i], kf, ((FeedConf *) a->pdata[i])->id);
    data = g_key_file_to_data(kf, NULL, NULL);
    g_mkdir_with_parents(dir, 0700);
    ok = g_file_set_contents(path, data, -1, err);
    g_free(data);
    g_free(dir);
    g_free(path);
    g_key_file_free(kf);
    return ok;
}

static char *
new_id(void)
{
    int n = 1;
    for (;;) {
        char *id = g_strdup_printf("canal-%d", n++);
        if (!feeds_find(id))
            return id;
        g_free(id);
    }
}

FeedConf *
feeds_add(const char *url, const char *title, const char *site)
{
    FeedConf *f = g_new0(FeedConf, 1);
    f->id = new_id();
    f->url = g_strdup(url);
    f->title = g_strdup(title && *title ? title : url);
    f->site = site && *site ? g_strdup(site) : NULL;
    f->title_auto = TRUE;
    g_ptr_array_add(feeds_get(), f);
    return f;
}

void
feeds_remove(const char *id)
{
    FeedConf *f = feeds_find(id);
    if (!f)
        return;
    store_forget_group(OTTER_FEEDS_ID, id);
    newsrc_mark_range(newsrc_get(OTTER_FEEDS_ID), id, 1, G_MAXINT64 - 1, FALSE);
    g_ptr_array_remove(feeds, f);
}

void
feeds_to_keyfile(GKeyFile *kf)
{
    GPtrArray *a = feeds_get();
    guint      i;
    for (i = 0; i < a->len; i++)
        conf_to_keyfile(a->pdata[i], kf, ((FeedConf *) a->pdata[i])->id);
}

guint
feeds_merge_keyfile(GKeyFile *kf, guint *updated)
{
    char **groups = g_key_file_get_groups(kf, NULL);
    guint  added = 0;
    int    i;

    *updated = 0;
    for (i = 0; groups[i]; i++) {
        FeedConf *n, *f;
        if (!g_str_has_prefix(groups[i], "canal-"))
            continue;
        n = conf_from_keyfile(kf, groups[i]);
        if (!n->url || !*n->url) {
            conf_free(n);
            continue;
        }
        f = feeds_find_url(n->url);
        if (f) {
            if (!n->title_auto) {
                g_free(f->title);
                f->title = g_strdup(n->title);
                f->title_auto = FALSE;
            }
            if (n->site && !f->site)
                f->site = g_strdup(n->site);
            conf_free(n);
            (*updated)++;
        } else {
            n->id = new_id();
            g_ptr_array_add(feeds_get(), n);
            added++;
        }
    }
    g_strfreev(groups);
    return added;
}

/* ====================================================================
 * Bajar y guardar (hilo aparte)
 * ==================================================================== */

void
feed_result_clear(FeedResult *r)
{
    g_free(r->title);
    g_free(r->site);
    memset(r, 0, sizeof *r);
}

/* Un valor para un encabezado: una sola línea, sin tabuladores */
static char *
one_line(const char *s)
{
    char *r = g_strdup(s ? s : "");
    g_strdelimit(r, "\t\r\n", ' ');
    return g_strstrip(r);
}

static char *
item_msgid(const char *feed_id, const char *guid)
{
    char *k = g_strconcat(feed_id, "|", guid, NULL);
    char *h = g_compute_checksum_for_string(G_CHECKSUM_SHA1, k, -1);
    char *id = g_strdup_printf("<%s@canal.otternews>", h);
    g_free(k);
    g_free(h);
    return id;
}

static gint
cmp_by_date(gconstpointer a, gconstpointer b)
{
    const FeedItem *x = *(FeedItem **) a, *y = *(FeedItem **) b;
    return x->date < y->date ? -1 : x->date > y->date;
}

/* guids: "número\tguid" por línea */
static GHashTable *
load_guids(const char *id, gint64 *max)
{
    GHashTable *h = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    char       *path = store_group_file(OTTER_FEEDS_ID, id, "guids"), *data = NULL;
    *max = 0;
    if (g_file_get_contents(path, &data, NULL, NULL)) {
        char **l = g_strsplit(data, "\n", -1);
        int    i;
        for (i = 0; l[i]; i++) {
            char  *tab = strchr(l[i], '\t');
            gint64 n;
            if (!tab)
                continue;
            n = g_ascii_strtoll(l[i], NULL, 10);
            g_hash_table_replace(h, g_strdup(tab + 1), GINT_TO_POINTER(1));
            if (n > *max)
                *max = n;
        }
        g_strfreev(l);
        g_free(data);
    }
    g_free(path);
    return h;
}

static void
append_file(const char *path, const char *data, gsize len)
{
    char *dir = g_path_get_dirname(path);
    int   fd;
    g_mkdir_with_parents(dir, 0700);
    g_free(dir);
    fd = g_open(path, O_WRONLY | O_CREAT | O_APPEND, 0600);
    if (fd >= 0) {
        if (write(fd, data, len) != (gssize) len)
            g_warning(_("Could not write %s: %s"), path, g_strerror(errno));
        close(fd);
    }
}

/* Deja las últimas FEEDS_MAX_ITEMS entradas; devuelve el número más bajo */
static gint64
trim(const char *id, gint64 high)
{
    gint64 low = high - FEEDS_MAX_ITEMS + 1;
    char  *path, *data = NULL;
    GString *keep;

    if (low <= 1)
        return 1;
    path = store_group_file(OTTER_FEEDS_ID, id, "guids");
    if (g_file_get_contents(path, &data, NULL, NULL)) {
        char **l = g_strsplit(data, "\n", -1);
        int    i;
        keep = g_string_new(NULL);
        for (i = 0; l[i]; i++) {
            char *tab = strchr(l[i], '\t');
            if (!tab)
                continue;
            if (g_ascii_strtoll(l[i], NULL, 10) >= low) {
                g_string_append(keep, l[i]);
                g_string_append_c(keep, '\n');
            } else {
                char *mid = item_msgid(id, tab + 1);
                store_delete_article(OTTER_FEEDS_ID, mid);
                g_free(mid);
            }
        }
        store_write_file(path, keep->str, keep->len);
        g_string_free(keep, TRUE);
        g_strfreev(l);
        g_free(data);
    }
    g_free(path);
    store_expire_over(OTTER_FEEDS_ID, id, low);
    return low;
}

gboolean
feeds_fetch(const char *id, const char *url, FeedResult *res, GError **err)
{
    char         *spath = store_group_file(OTTER_FEEDS_ID, id, "http");
    GKeyFile     *state = g_key_file_new();
    char         *etag, *lm;
    HttpResponse *r;
    Feed         *f;
    GHashTable   *seen;
    GPtrArray    *fresh;
    GString      *over, *guids;
    gint64        max, low = 1, now = g_get_real_time() / G_USEC_PER_SEC;
    guint         i;

    memset(res, 0, sizeof *res);
    g_key_file_load_from_file(state, spath, G_KEY_FILE_NONE, NULL);
    etag = g_key_file_get_string(state, "http", "etag", NULL);
    lm = g_key_file_get_string(state, "http", "last_modified", NULL);
    seen = load_guids(id, &max);
    res->first_time = max == 0;
    /* si la caché se borró, el pedido no puede ser condicional */
    r = http_get(url, max ? etag : NULL, max ? lm : NULL, NULL, err);
    g_free(etag);
    g_free(lm);
    if (!r)
        goto fail;
    if (r->status == 304) {
        res->not_modified = TRUE;
        res->high = max;
        http_response_free(r);
        g_hash_table_destroy(seen);
        g_key_file_free(state);
        g_free(spath);
        return TRUE;
    }
    f = feed_parse(g_bytes_get_data(r->body, NULL), g_bytes_get_size(r->body),
                   r->final_url, err);
    if (!f) {
        if (err && !*err)
            g_set_error(err, FEEDS_ERROR, 1, _("What is at %s is not an RSS or Atom feed"),
                        url);
        http_response_free(r);
        goto fail;
    }
    res->title = g_strdup(f->title);
    res->site = g_strdup(f->link);

    /* las nuevas, de la más vieja a la más nueva; las que no traen fecha
     * quedan en el orden del canal (que suele ir de la más nueva a la más
     * vieja) */
    fresh = g_ptr_array_new();
    for (i = f->items->len; i > 0; i--) {
        FeedItem *it = f->items->pdata[i - 1];
        if (g_hash_table_contains(seen, it->guid))
            continue;
        g_hash_table_add(seen, g_strdup(it->guid));
        if (!it->date)
            it->date = now - (gint64) i;   /* conserva el orden */
        g_ptr_array_add(fresh, it);
    }
    g_ptr_array_sort(fresh, cmp_by_date);

    over = g_string_new(NULL);
    guids = g_string_new(NULL);
    for (i = 0; i < fresh->len; i++) {
        FeedItem *it = fresh->pdata[i];
        gint64    num = ++max;
        char     *msgid = item_msgid(id, it->guid);
        char     *subj = one_line(it->title), *from = one_line(it->author ? it->author : f->title);
        char     *date = mime_format_date(it->date), *link = one_line(it->link);
        char     *g1 = one_line(it->guid);
        GString  *art = g_string_new(NULL);
        GBytes   *b;
        int       lines = 0;
        const char *p;

        g_string_append_printf(art, "Message-ID: %s\nFrom: %s\nSubject: %s\nDate: %s\n"
                               "Newsgroups: %s\n", msgid, from, subj, date, id);
        if (*link)
            g_string_append_printf(art, "Content-Base: %s\nX-Link: %s\n", link, link);
        g_string_append_printf(art, "Content-Type: text/%s; charset=UTF-8\n\n%s\n",
                               it->html ? "html" : "plain", it->content ? it->content : "");
        for (p = art->str; *p; p++)
            lines += *p == '\n';
        b = g_bytes_new(art->str, art->len);
        store_save_article(OTTER_FEEDS_ID, msgid, b);
        g_string_append_printf(over, "%" G_GINT64_FORMAT "\t%s\t%s\t%s\t%s\t\t%" G_GSIZE_FORMAT
                               "\t%d\n", num, subj, from, date, msgid, art->len, lines);
        g_string_append_printf(guids, "%" G_GINT64_FORMAT "\t%s\n", num, g1);
        g_bytes_unref(b);
        g_string_free(art, TRUE);
        g_free(msgid); g_free(subj); g_free(from); g_free(date); g_free(link); g_free(g1);
    }
    if (guids->len) {
        char *gpath = store_group_file(OTTER_FEEDS_ID, id, "guids");
        append_file(gpath, guids->str, guids->len);
        g_free(gpath);
        store_append_over(OTTER_FEEDS_ID, id, over->str, over->len);
    }
    res->added = fresh->len;
    res->high = max;
    low = trim(id, max);
    store_set_range(OTTER_FEEDS_ID, id, low, max);

    g_key_file_set_string(state, "http", "etag", r->etag ? r->etag : "");
    g_key_file_set_string(state, "http", "last_modified", r->last_modified ? r->last_modified : "");
    {
        char *data = g_key_file_to_data(state, NULL, NULL);
        store_write_file(spath, data, strlen(data));
        g_free(data);
    }
    g_string_free(over, TRUE);
    g_string_free(guids, TRUE);
    g_ptr_array_free(fresh, TRUE);
    feed_free(f);
    http_response_free(r);
    g_hash_table_destroy(seen);
    g_key_file_free(state);
    g_free(spath);
    return TRUE;

fail:
    g_hash_table_destroy(seen);
    g_key_file_free(state);
    g_free(spath);
    return FALSE;
}

gboolean
feeds_probe(const char *url, char **feed_url, char **title, char **site, guint *items,
            GError **err)
{
    char         *u = g_strstrip(g_strdup(url));
    HttpResponse *r;
    Feed         *f;
    int           step;
    gboolean      guessed = FALSE;

    if (!strstr(u, "://")) {           /* "tilde.club/~ana" → https:// */
        char *t = g_strconcat("https://", u, NULL);
        g_free(u);
        u = t;
        guessed = TRUE;
    }
    for (step = 0; step < 2; step++) {
        char *found;
        GError *e = NULL;
        r = http_get(u, NULL, NULL, NULL, &e);
        if (!r && guessed && step == 0 && e->domain != HTTP_ERROR) {
            /* sin «https://» escrito y no anduvo: probar sin cifrar */
            char *t = g_strconcat("http://", u + 8, NULL);
            g_clear_error(&e);
            g_free(u);
            u = t;
            r = http_get(u, NULL, NULL, NULL, &e);
        }
        if (!r) {
            g_propagate_error(err, e);
            g_free(u);
            return FALSE;
        }
        f = feed_parse(g_bytes_get_data(r->body, NULL), g_bytes_get_size(r->body),
                       r->final_url, NULL);
        if (f) {
            *feed_url = g_strdup(r->final_url);
            *title = g_strdup(f->title);
            *site = g_strdup(f->link);
            *items = f->items->len;
            feed_free(f);
            http_response_free(r);
            g_free(u);
            return TRUE;
        }
        /* no es un canal: ¿es una página que anuncia uno? */
        found = step == 0 ? feed_discover(g_bytes_get_data(r->body, NULL),
                                          g_bytes_get_size(r->body), r->final_url) : NULL;
        http_response_free(r);
        if (!found)
            break;
        g_free(u);
        u = found;
    }
    g_set_error(err, FEEDS_ERROR, 1, _("There is no RSS or Atom feed at "
                                       "%s, nor a page that announces one."), u);
    g_free(u);
    return FALSE;
}
