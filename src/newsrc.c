/* newsrc.c - suscripciones y marcas de leído, en formato .newsrc
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <stdlib.h>
#include <string.h>
#include <glib/gstdio.h>
#include "newsrc.h"
#include "i18n.h"

typedef struct {
    gint64 lo, hi;
} Range;

typedef struct {
    char    *name;
    gboolean subscribed;
    GArray  *ranges;      /* Range, ordenados y sin solaparse */
} Entry;

struct _Newsrc {
    char       *id;
    char       *path;
    GPtrArray  *entries;  /* Entry*, en el orden del archivo */
    GHashTable *by_name;  /* nombre → Entry* */
    GPtrArray  *subs;     /* caché de newsrc_subscribed */
    gboolean    dirty;
};

static GHashTable *all;   /* id → Newsrc* */
static guint       save_timer;

static void
entry_free(Entry *e)
{
    g_free(e->name);
    g_array_free(e->ranges, TRUE);
    g_free(e);
}

static void
newsrc_free(Newsrc *nr)
{
    g_free(nr->id);
    g_free(nr->path);
    g_ptr_array_free(nr->entries, TRUE);
    g_hash_table_destroy(nr->by_name);
    if (nr->subs)
        g_ptr_array_free(nr->subs, TRUE);
    g_free(nr);
}

static Entry *
entry_get(Newsrc *nr, const char *group, gboolean create)
{
    Entry *e = g_hash_table_lookup(nr->by_name, group);
    if (!e && create) {
        e = g_new0(Entry, 1);
        e->name = g_strdup(group);
        e->ranges = g_array_new(FALSE, FALSE, sizeof(Range));
        g_ptr_array_add(nr->entries, e);
        g_hash_table_insert(nr->by_name, e->name, e);
    }
    return e;
}

/* Agrega lo..hi y junta los tramos que se tocan */
static void
ranges_add(GArray *r, gint64 lo, gint64 hi)
{
    GArray *out = g_array_sized_new(FALSE, FALSE, sizeof(Range), r->len + 1);
    Range   n = { lo, hi };
    guint   i;
    gboolean placed = FALSE;

    for (i = 0; i < r->len; i++) {
        Range c = g_array_index(r, Range, i);
        if (c.hi + 1 < n.lo) {
            g_array_append_val(out, c);
        } else if (n.hi + 1 < c.lo) {
            if (!placed) {
                g_array_append_val(out, n);
                placed = TRUE;
            }
            g_array_append_val(out, c);
        } else {
            n.lo = MIN(n.lo, c.lo);
            n.hi = MAX(n.hi, c.hi);
        }
    }
    if (!placed)
        g_array_append_val(out, n);
    g_array_set_size(r, 0);
    g_array_append_vals(r, out->data, out->len);
    g_array_free(out, TRUE);
}

static void
ranges_remove(GArray *r, gint64 lo, gint64 hi)
{
    GArray *out = g_array_sized_new(FALSE, FALSE, sizeof(Range), r->len + 1);
    guint   i;

    for (i = 0; i < r->len; i++) {
        Range c = g_array_index(r, Range, i);
        if (c.hi < lo || c.lo > hi) {
            g_array_append_val(out, c);
            continue;
        }
        if (c.lo < lo) {
            Range a = { c.lo, lo - 1 };
            g_array_append_val(out, a);
        }
        if (c.hi > hi) {
            Range b = { hi + 1, c.hi };
            g_array_append_val(out, b);
        }
    }
    g_array_set_size(r, 0);
    g_array_append_vals(r, out->data, out->len);
    g_array_free(out, TRUE);
}

static void
parse_line(Newsrc *nr, char *line, gboolean merge)
{
    char  *sep = strpbrk(line, ":!");
    Entry *e;
    char **parts;
    int    i;

    if (!sep || sep == line)
        return;
    *sep = sep[0] == ':' ? ':' : '!';
    {
        char *name = g_strstrip(g_strndup(line, sep - line));
        e = entry_get(nr, name, TRUE);
        g_free(name);
    }
    if (merge)
        e->subscribed |= *sep == ':';
    else
        e->subscribed = *sep == ':';
    parts = g_strsplit(sep + 1, ",", -1);
    for (i = 0; parts[i]; i++) {
        char  *s = g_strstrip(parts[i]), *dash;
        gint64 lo, hi;
        if (!*s)
            continue;
        dash = strchr(s, '-');
        lo = g_ascii_strtoll(s, NULL, 10);
        hi = dash ? g_ascii_strtoll(dash + 1, NULL, 10) : lo;
        if (lo > 0 && hi >= lo)
            ranges_add(e->ranges, lo, hi);
    }
    g_strfreev(parts);
}

Newsrc *
newsrc_get(const char *id)
{
    Newsrc *nr;
    char   *data = NULL, *name;

    if (!all)
        all = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, (GDestroyNotify) newsrc_free);
    nr = g_hash_table_lookup(all, id);
    if (nr)
        return nr;

    nr = g_new0(Newsrc, 1);
    nr->id = g_strdup(id);
    name = g_strconcat("newsrc-", id, NULL);
    nr->path = g_build_filename(g_get_user_config_dir(), "otternews", name, NULL);
    g_free(name);
    nr->entries = g_ptr_array_new_with_free_func((GDestroyNotify) entry_free);
    nr->by_name = g_hash_table_new(g_str_hash, g_str_equal);
    if (g_file_get_contents(nr->path, &data, NULL, NULL)) {
        char **lines = g_strsplit(data, "\n", -1);
        int    i;
        for (i = 0; lines[i]; i++)
            if (lines[i][0] && lines[i][0] != '#')
                parse_line(nr, lines[i], FALSE);
        g_strfreev(lines);
        g_free(data);
    }
    g_hash_table_insert(all, nr->id, nr);
    return nr;
}

char *
newsrc_to_text(Newsrc *nr)
{
    GString *s = g_string_new(NULL);
    guint    i, k;

    for (i = 0; i < nr->entries->len; i++) {
        Entry *e = nr->entries->pdata[i];
        if (!e->subscribed && e->ranges->len == 0)
            continue;
        g_string_append_printf(s, "%s%c ", e->name, e->subscribed ? ':' : '!');
        for (k = 0; k < e->ranges->len; k++) {
            Range r = g_array_index(e->ranges, Range, k);
            if (k)
                g_string_append_c(s, ',');
            if (r.lo == r.hi)
                g_string_append_printf(s, "%" G_GINT64_FORMAT, r.lo);
            else
                g_string_append_printf(s, "%" G_GINT64_FORMAT "-%" G_GINT64_FORMAT, r.lo, r.hi);
        }
        g_string_append_c(s, '\n');
    }
    return g_string_free(s, FALSE);
}

static void
save_one(Newsrc *nr)
{
    char *text = newsrc_to_text(nr);
    char *dir = g_path_get_dirname(nr->path), *tmp;

    g_mkdir_with_parents(dir, 0700);
    tmp = g_strconcat(nr->path, ".nuevo", NULL);
    if (g_file_set_contents(tmp, text, -1, NULL))
        g_rename(tmp, nr->path);
    g_free(tmp);
    g_free(dir);
    g_free(text);
    nr->dirty = FALSE;
}

void
newsrc_save_all(void)
{
    GHashTableIter it;
    gpointer       v;

    if (save_timer) {
        g_source_remove(save_timer);
        save_timer = 0;
    }
    if (!all)
        return;
    g_hash_table_iter_init(&it, all);
    while (g_hash_table_iter_next(&it, NULL, &v))
        if (((Newsrc *) v)->dirty)
            save_one(v);
}

static gboolean
on_save_timer(gpointer data)
{
    save_timer = 0;
    newsrc_save_all();
    return FALSE;
}

static void
touch(Newsrc *nr)
{
    nr->dirty = TRUE;
    if (!save_timer)
        save_timer = g_timeout_add_seconds(3, on_save_timer, NULL);
}

void
newsrc_merge_text(Newsrc *nr, const char *text)
{
    char **lines = g_strsplit(text ? text : "", "\n", -1);
    int    i;
    for (i = 0; lines[i]; i++)
        if (lines[i][0] && lines[i][0] != '#')
            parse_line(nr, lines[i], TRUE);
    g_strfreev(lines);
    if (nr->subs) {
        g_ptr_array_free(nr->subs, TRUE);
        nr->subs = NULL;
    }
    touch(nr);
}

void
newsrc_forget(const char *id)
{
    Newsrc *nr = newsrc_get(id);
    g_unlink(nr->path);
    g_hash_table_remove(all, id);
}

GPtrArray *
newsrc_subscribed(Newsrc *nr)
{
    guint i;
    if (!nr->subs) {
        nr->subs = g_ptr_array_new();
        for (i = 0; i < nr->entries->len; i++) {
            Entry *e = nr->entries->pdata[i];
            if (e->subscribed)
                g_ptr_array_add(nr->subs, e->name);
        }
    }
    return nr->subs;
}

gboolean
newsrc_is_subscribed(Newsrc *nr, const char *group)
{
    Entry *e = entry_get(nr, group, FALSE);
    return e && e->subscribed;
}

void
newsrc_set_subscribed(Newsrc *nr, const char *group, gboolean on)
{
    Entry *e = entry_get(nr, group, on);
    if (!e || e->subscribed == on)
        return;
    if (on) {      /* al final de la lista */
        guint i;
        for (i = 0; i < nr->entries->len; i++)
            if (nr->entries->pdata[i] == e) {
                g_ptr_array_steal_index(nr->entries, i);   /* sin liberarla */
                g_ptr_array_add(nr->entries, e);
                break;
            }
    }
    e->subscribed = on;
    if (nr->subs) {
        g_ptr_array_free(nr->subs, TRUE);
        nr->subs = NULL;
    }
    touch(nr);
}

gboolean
newsrc_is_read(Newsrc *nr, const char *group, gint64 num)
{
    Entry *e = entry_get(nr, group, FALSE);
    guint  lo = 0, hi;

    if (!e)
        return FALSE;
    hi = e->ranges->len;
    while (lo < hi) {      /* búsqueda binaria */
        guint mid = (lo + hi) / 2;
        Range r = g_array_index(e->ranges, Range, mid);
        if (num < r.lo)
            hi = mid;
        else if (num > r.hi)
            lo = mid + 1;
        else
            return TRUE;
    }
    return FALSE;
}

void
newsrc_mark_range(Newsrc *nr, const char *group, gint64 lo, gint64 hi, gboolean read)
{
    Entry *e;
    if (lo < 1)
        lo = 1;
    if (hi < lo)
        return;
    e = entry_get(nr, group, TRUE);
    if (read)
        ranges_add(e->ranges, lo, hi);
    else
        ranges_remove(e->ranges, lo, hi);
    touch(nr);
}

void
newsrc_mark(Newsrc *nr, const char *group, gint64 num, gboolean read)
{
    if (newsrc_is_read(nr, group, num) != read)
        newsrc_mark_range(nr, group, num, num, read);
}

gint64
newsrc_count_unread(Newsrc *nr, const char *group, gint64 lo, gint64 hi)
{
    Entry *e = entry_get(nr, group, FALSE);
    gint64 n;
    guint  i;

    if (hi < lo)
        return 0;
    n = hi - lo + 1;
    for (i = 0; e && i < e->ranges->len; i++) {
        Range r = g_array_index(e->ranges, Range, i);
        gint64 a = MAX(r.lo, lo), b = MIN(r.hi, hi);
        if (b >= a)
            n -= b - a + 1;
    }
    return n;
}

gboolean
newsrc_has_marks(Newsrc *nr, const char *group)
{
    Entry *e = entry_get(nr, group, FALSE);
    return e && e->ranges->len > 0;
}
