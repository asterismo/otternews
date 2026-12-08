/* threader.c - temas tipo foro (algoritmo de JWZ simplificado)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "threader.h"
#include "i18n.h"

typedef struct Node Node;
struct Node {
    char      *id;
    Overview  *ov;
    Node      *parent;
    GPtrArray *kids;       /* Node* */
    gint64     first;      /* fecha del primer mensaje del subárbol (caché) */
    gboolean   first_ok;
};

static Node *
node_get(GHashTable *table, const char *id)
{
    Node *n = g_hash_table_lookup(table, id);
    if (!n) {
        n = g_new0(Node, 1);
        n->id = g_strdup(id);
        n->kids = g_ptr_array_new();
        g_hash_table_insert(table, n->id, n);
    }
    return n;
}

static void
node_free(Node *n)
{
    g_ptr_array_free(n->kids, TRUE);
    g_free(n->id);
    g_free(n);
}

static gboolean
is_ancestor(Node *a, Node *of)
{
    for (; of; of = of->parent)
        if (of == a)
            return TRUE;
    return FALSE;
}

static void
link_nodes(Node *parent, Node *child)
{
    if (child->parent || parent == child || is_ancestor(child, parent))
        return;
    child->parent = parent;
    g_ptr_array_add(parent->kids, child);
}

static gint64
first_date(Node *n)
{
    guint i;
    if (n->first_ok)
        return n->first;
    n->first = n->ov ? n->ov->date : G_MAXINT64;
    for (i = 0; i < n->kids->len; i++) {
        gint64 d = first_date(n->kids->pdata[i]);
        if (d < n->first)
            n->first = d;
    }
    n->first_ok = TRUE;
    return n->first;
}

static Overview *
first_message(Node *n)
{
    Overview *best = n->ov;
    guint     i;
    for (i = 0; i < n->kids->len; i++) {
        Overview *o = first_message(n->kids->pdata[i]);
        if (o && (!best || o->date < best->date))
            best = o;
    }
    return best;
}

static gint
cmp_nodes(gconstpointer a, gconstpointer b)
{
    Node  *x = *(Node **) a, *y = *(Node **) b;
    gint64 dx = first_date(x), dy = first_date(y);
    if (dx != dy)
        return dx < dy ? -1 : 1;
    if (x->ov && y->ov && x->ov->number != y->ov->number)
        return x->ov->number < y->ov->number ? -1 : 1;
    return strcmp(x->id, y->id);
}

/* Saca los nodos de artículos que nunca vimos, subiendo a sus hijos */
static void
prune(GPtrArray *list, gboolean is_root)
{
    guint i = 0;
    while (i < list->len) {
        Node *c = list->pdata[i];
        prune(c->kids, FALSE);
        if (!c->ov && c->kids->len == 0) {
            g_ptr_array_remove_index(list, i);
            continue;
        }
        /* una raíz vacía que junta varias respuestas se queda; si no, se sube */
        if (!c->ov && (!is_root || c->kids->len == 1)) {
            GPtrArray *kids = c->kids;
            guint      k;
            g_ptr_array_remove_index(list, i);
            for (k = 0; k < kids->len; k++) {
                Node *kid = kids->pdata[k];
                kid->parent = c->parent;
                g_ptr_array_insert(list, i + k, kid);
            }
            g_ptr_array_set_size(kids, 0);
            continue;
        }
        i++;
    }
}

static char *
norm_subject(const char *s)
{
    char *t = mime_strip_re(s), *l = g_utf8_strdown(t, -1), *r = l, *w = l;
    gboolean sp = FALSE;
    g_free(t);
    for (; *r; r++) {
        if (*r == ' ' || *r == '\t') {
            sp = TRUE;
            continue;
        }
        if (sp && w > l)
            *w++ = ' ';
        sp = FALSE;
        *w++ = *r;
    }
    *w = '\0';
    return l;
}

/* Las raíces "Re: X" (referencias perdidas) van bajo la raíz que empezó "X" */
static void
merge_by_subject(GPtrArray *roots)
{
    GHashTable *by = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    GPtrArray  *ordered = g_ptr_array_new();
    guint       i;

    for (i = 0; i < roots->len; i++)
        g_ptr_array_add(ordered, roots->pdata[i]);
    g_ptr_array_sort(ordered, cmp_nodes);
    for (i = 0; i < ordered->len; i++) {
        Node     *r = ordered->pdata[i];
        Overview *m = first_message(r);
        char     *key;
        Node     *existing;
        if (!m)
            continue;
        key = norm_subject(m->subject);
        if (!*key) {
            g_free(key);
            continue;
        }
        existing = g_hash_table_lookup(by, key);
        if (!existing) {
            g_hash_table_insert(by, key, r);
        } else {
            if (mime_is_reply(m->subject)) {
                r->parent = existing;
                g_ptr_array_add(existing->kids, r);
                g_ptr_array_remove(roots, r);
            }
            g_free(key);
        }
    }
    g_ptr_array_free(ordered, TRUE);
    g_hash_table_destroy(by);
}

static void
walk(Node *n, int depth, Overview *parent, GPtrArray *posts)
{
    guint i;
    if (n->ov) {
        TPost *p = g_new0(TPost, 1);
        p->ov = n->ov;
        p->depth = depth;
        p->parent = parent;
        g_ptr_array_add(posts, p);
        depth++;
        parent = n->ov;
    }
    g_ptr_array_sort(n->kids, cmp_nodes);
    for (i = 0; i < n->kids->len; i++)
        walk(n->kids->pdata[i], depth, parent, posts);
}

static void
topic_free(Topic *t)
{
    g_ptr_array_free(t->tree, TRUE);
    g_free(t->root_id);
    g_free(t->subject);
    g_free(t);
}

static gint
cmp_topics(gconstpointer a, gconstpointer b)
{
    const Topic *x = *(Topic **) a, *y = *(Topic **) b;
    if (x->last != y->last)
        return x->last > y->last ? -1 : 1;
    return strcmp(x->root_id, y->root_id);
}

GPtrArray *
threader_build(GPtrArray *overviews)
{
    GHashTable    *table = g_hash_table_new_full(g_str_hash, g_str_equal, NULL,
                                                 (GDestroyNotify) node_free);
    GPtrArray     *roots = g_ptr_array_new(), *topics;
    GHashTableIter it;
    gpointer       v;
    guint          i;

    for (i = 0; i < overviews->len; i++) {
        Overview *m = overviews->pdata[i];
        char     *id;
        Node     *n, *prev = NULL;
        int       k;

        id = m->msgid && *m->msgid ? g_strdup(m->msgid)
                                   : g_strdup_printf("<sin-id-%" G_GINT64_FORMAT "@otternews>",
                                                     m->number);
        n = node_get(table, id);
        if (n->ov) {               /* Message-ID repetido: quedan los dos */
            char *dup = g_strdup_printf("<dup-%" G_GINT64_FORMAT "-%s>", m->number, id);
            n = node_get(table, dup);
            g_free(dup);
        }
        g_free(id);
        n->ov = m;

        for (k = 0; m->refs && m->refs[k]; k++) {
            Node *r = node_get(table, m->refs[k]);
            if (prev)
                link_nodes(prev, r);
            prev = r;
        }
        /* las References del propio artículo deciden su padre */
        if (n->parent && n->parent != prev) {
            g_ptr_array_remove(n->parent->kids, n);
            n->parent = NULL;
        }
        if (prev && !is_ancestor(n, prev))
            link_nodes(prev, n);
    }

    g_hash_table_iter_init(&it, table);
    while (g_hash_table_iter_next(&it, NULL, &v))
        if (!((Node *) v)->parent)
            g_ptr_array_add(roots, v);
    prune(roots, TRUE);
    merge_by_subject(roots);

    topics = g_ptr_array_new_with_free_func((GDestroyNotify) topic_free);
    for (i = 0; i < roots->len; i++) {
        Node      *r = roots->pdata[i];
        GPtrArray *posts = g_ptr_array_new_with_free_func(g_free);
        Topic     *t;
        guint      k;

        walk(r, 0, NULL, posts);
        if (!posts->len) {
            g_ptr_array_free(posts, TRUE);
            continue;
        }
        t = g_new0(Topic, 1);
        t->root_id = g_strdup(r->id);
        t->tree = posts;
        t->starter = ((TPost *) posts->pdata[0])->ov;
        t->subject = mime_strip_re(t->starter->subject);
        if (!*t->subject) {
            g_free(t->subject);
            t->subject = g_strdup(_("(no subject)"));
        }
        for (k = 0; k < posts->len; k++) {
            gint64 d = ((TPost *) posts->pdata[k])->ov->date;
            if (d > t->last)
                t->last = d;
        }
        g_ptr_array_add(topics, t);
    }
    g_ptr_array_sort(topics, cmp_topics);
    g_ptr_array_free(roots, TRUE);
    g_hash_table_destroy(table);
    return topics;
}

static gint
cmp_chrono(gconstpointer a, gconstpointer b)
{
    const TPost *x = *(TPost **) a, *y = *(TPost **) b;
    if (x->ov->date != y->ov->date)
        return x->ov->date < y->ov->date ? -1 : 1;
    return x->ov->number < y->ov->number ? -1 : x->ov->number > y->ov->number;
}

GPtrArray *
topic_chronological(const Topic *t)
{
    GPtrArray *v = g_ptr_array_sized_new(t->tree->len);
    guint      i;
    for (i = 0; i < t->tree->len; i++)
        g_ptr_array_add(v, t->tree->pdata[i]);
    g_ptr_array_sort(v, cmp_chrono);
    return v;
}
