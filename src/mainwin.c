/* mainwin.c - ventana principal de OtterNews
 *
 * Tres paneles, como PelicanMail: a la izquierda los servidores con sus
 * grupos suscriptos (y los no leídos), al medio los temas del grupo como
 * en un foro, a la derecha el tema abierto.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <gtk/gtk.h>
#include <gdk/gdkkeysyms.h>
#include "mainwin.h"
#include "tbstyle.h"
#include "server.h"
#include "newsrc.h"
#include "store.h"
#include "sync.h"
#include "threader.h"
#include "threadview.h"
#include "prefs.h"
#include "icons.h"
#include "serverdlg.h"
#include "groupsdlg.h"
#include "compose.h"
#include "backup.h"
#include "feeds.h"
#include "feeddlg.h"
#include "searchdlg.h"
#include "offline.h"
#include "migrate.h"
#include "otternews.h"
#include "i18n.h"

enum { G_ICON, G_MARKUP, G_SERVER, G_GROUP, G_UNREAD, G_N };
enum { T_MARKUP, T_SUBJECT, T_NEW, T_LAST_SORT, T_UNREAD, T_ROOT, T_TOOLTIP, T_N };

struct _MainWin {
    GtkWidget     *window, *hpaned, *inner, *status;
    GtkTreeStore  *gstore;
    GtkWidget     *gview;
    GtkListStore  *tstore;
    GtkWidget     *tview, *topics_title, *search, *search_in;
    ThreadView    *tv;
    GtkWidget     *mi_view[2], *mi_unread_only, *mi_expand, *mi_mono;
    GtkWidget     *tb_new, *tb_reply, *tb_read, *mi_new, *mi_reply;
    char          *cur_server, *cur_group;
    GPtrArray     *overviews;      /* Overview* del grupo actual */
    GPtrArray     *topics;         /* Topic* */
    GHashTable    *session_pw;     /* id → contraseña escrita en esta sesión */
    GHashTable    *asking;         /* servidores con un diálogo abierto */
    GHashTable    *text_cache;     /* msgid → cuerpo en minúsculas (búsqueda) */
    GHashTable    *own_posts;      /* "servidor\ngrupo": publicamos ahí hace poco */
    guint          refresh_timer, search_timer;
    gboolean       syncing_menu, filling;
    /* buscar en el tema abierto: en la barra de estado, como un navegador */
    GtkWidget     *findbar, *find_entry, *find_count, *find_prev, *find_next;
    guint          find_timer;
    char          *find_synced;    /* lo que vino del buscador de temas */
    gint64         bodies_shown;   /* cuándo se avisó que un grupo quedó bajado */
};

static void refresh_group_counts(MainWin *mw, const char *sid, const char *group);
static void fill_tree(MainWin *mw);
static void fill_topics(MainWin *mw, const char *keep_root);
static void info_box(MainWin *mw, GtkMessageType type, const char *primary,
                     const char *secondary);
static void load_topics(MainWin *mw, gboolean keep_selection);
static void update_actions(MainWin *mw);

/* ====================================================================
 * Utilidades
 * ==================================================================== */

static void
set_status(MainWin *mw, const char *fmt, ...)
{
    va_list ap;
    char   *s;
    va_start(ap, fmt);
    s = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    gtk_statusbar_pop(GTK_STATUSBAR(mw->status), 0);
    gtk_statusbar_push(GTK_STATUSBAR(mw->status), 0, s);
    g_free(s);
}

static gboolean
is_feeds(const char *sid)
{
    return !g_strcmp0(sid, OTTER_FEEDS_ID);
}

/* El nombre de un grupo para mostrar: el título, si es un canal */
static const char *
group_label(const char *sid, const char *group)
{
    return is_feeds(sid) ? feeds_label(group) : group;
}

static void
sync_feeds(MainWin *mw)
{
    GPtrArray *a = feeds_get();
    guint      i;
    for (i = 0; i < a->len; i++) {
        FeedConf *f = a->pdata[i];
        sync_feed(f->id, f->url, f->title);
    }
}

static const char *
password_for(MainWin *mw, const Server *s)
{
    const char *p = g_hash_table_lookup(mw->session_pw, s->id);
    return p ? p : s->password;
}

static void
start_server(MainWin *mw, const Server *s)
{
    sync_start(s, password_for(mw, s));
}

static void
sync_subscribed(MainWin *mw, const Server *s)
{
    GPtrArray *subs = newsrc_subscribed(newsrc_get(s->id));
    guint      i;
    for (i = 0; i < subs->len; i++)
        sync_group(s->id, subs->pdata[i], prefs.initial_articles);
}

static void
sync_all(MainWin *mw)
{
    GPtrArray *a = servers_get();
    guint      i;
    for (i = 0; i < a->len; i++) {
        if (!sync_running(((Server *) a->pdata[i])->id))
            start_server(mw, a->pdata[i]);
        sync_subscribed(mw, a->pdata[i]);
    }
    sync_feeds(mw);
}

static Server *
cur_server(MainWin *mw)
{
    return servers_find(mw->cur_server);
}

/* ====================================================================
 * Panel izquierdo: servidores y grupos
 * ==================================================================== */

static gint64
group_unread(const char *sid, const char *group, gboolean *known)
{
    gint64 lo, hi;
    if (!store_get_range(sid, group, &lo, &hi)) {
        if (known)
            *known = FALSE;
        return 0;
    }
    if (known)
        *known = TRUE;
    return newsrc_count_unread(newsrc_get(sid), group, MAX(lo, 1), hi);
}

static char *
group_markup(const char *sid, const char *group, gint64 unread)
{
    char *esc = g_markup_escape_text(group_label(sid, group), -1), *m;
    if (unread > 0)
        m = g_strdup_printf("<b>%s</b> <span foreground=\"" OTTER_RIVER "\">(%" G_GINT64_FORMAT
                            ")</span>", esc, unread);
    else
        m = g_strdup(esc);
    g_free(esc);
    return m;
}

static gboolean
find_row(MainWin *mw, const char *sid, const char *group, GtkTreeIter *out)
{
    GtkTreeModel *m = GTK_TREE_MODEL(mw->gstore);
    GtkTreeIter   it, ch;
    gboolean      ok = gtk_tree_model_get_iter_first(m, &it);

    while (ok) {
        char *s;
        gtk_tree_model_get(m, &it, G_SERVER, &s, -1);
        if (!g_strcmp0(s, sid)) {
            g_free(s);
            if (!group) {
                *out = it;
                return TRUE;
            }
            ok = gtk_tree_model_iter_children(m, &ch, &it);
            while (ok) {
                char *g;
                gtk_tree_model_get(m, &ch, G_GROUP, &g, -1);
                if (!g_strcmp0(g, group)) {
                    g_free(g);
                    *out = ch;
                    return TRUE;
                }
                g_free(g);
                ok = gtk_tree_model_iter_next(m, &ch);
            }
            return FALSE;
        }
        g_free(s);
        ok = gtk_tree_model_iter_next(m, &it);
    }
    return FALSE;
}

static void
refresh_group_counts(MainWin *mw, const char *sid, const char *group)
{
    GtkTreeIter it;
    gint64      n;
    char       *m;

    if (!find_row(mw, sid, group, &it))
        return;
    n = group_unread(sid, group, NULL);
    m = group_markup(sid, group, n);
    gtk_tree_store_set(mw->gstore, &it, G_MARKUP, m, G_UNREAD, (int) MIN(n, G_MAXINT), -1);
    g_free(m);
}

static void
fill_tree(MainWin *mw)
{
    GPtrArray        *a = servers_get();
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->gview));
    guint             i, k;

    mw->filling = TRUE;
    gtk_tree_store_clear(mw->gstore);
    for (i = 0; i < a->len; i++) {
        Server      *s = a->pdata[i];
        GtkTreeIter  srv, g;
        GPtrArray   *subs = newsrc_subscribed(newsrc_get(s->id));
        char        *esc = g_markup_escape_text(server_label(s), -1);
        char        *m = g_strdup_printf("<b>%s</b>", esc);

        gtk_tree_store_append(mw->gstore, &srv, NULL);
        gtk_tree_store_set(mw->gstore, &srv, G_ICON, OTTER_STOCK_SERVER, G_MARKUP, m,
                           G_SERVER, s->id, G_GROUP, NULL, G_UNREAD, 0, -1);
        g_free(m);
        g_free(esc);
        for (k = 0; k < subs->len; k++) {
            const char *grp = subs->pdata[k];
            gint64      n = group_unread(s->id, grp, NULL);
            m = group_markup(s->id, grp, n);
            gtk_tree_store_append(mw->gstore, &g, &srv);
            gtk_tree_store_set(mw->gstore, &g, G_ICON, OTTER_STOCK_GROUP, G_MARKUP, m,
                               G_SERVER, s->id, G_GROUP, grp,
                               G_UNREAD, (int) MIN(n, G_MAXINT), -1);
            g_free(m);
        }
    }
    /* los canales RSS, siempre al final */
    {
        GPtrArray  *fa = feeds_get();
        GtkTreeIter top, g;
        gtk_tree_store_append(mw->gstore, &top, NULL);
        gtk_tree_store_set(mw->gstore, &top, G_ICON, OTTER_STOCK_FEED,
                           G_MARKUP, _("<b>RSS Feeds</b>"), G_SERVER, OTTER_FEEDS_ID,
                           G_GROUP, NULL, G_UNREAD, 0, -1);
        for (k = 0; k < fa->len; k++) {
            FeedConf *f = fa->pdata[k];
            gint64    n = group_unread(OTTER_FEEDS_ID, f->id, NULL);
            char     *m = group_markup(OTTER_FEEDS_ID, f->id, n);
            gtk_tree_store_append(mw->gstore, &g, &top);
            gtk_tree_store_set(mw->gstore, &g, G_ICON, OTTER_STOCK_FEED, G_MARKUP, m,
                               G_SERVER, OTTER_FEEDS_ID, G_GROUP, f->id,
                               G_UNREAD, (int) MIN(n, G_MAXINT), -1);
            g_free(m);
        }
    }
    gtk_tree_view_expand_all(GTK_TREE_VIEW(mw->gview));
    mw->filling = FALSE;

    /* volver a seleccionar lo que estaba */
    if (mw->cur_server) {
        GtkTreeIter it;
        if (find_row(mw, mw->cur_server, mw->cur_group, &it))
            gtk_tree_selection_select_iter(sel, &it);
    }
}

/* ====================================================================
 * Panel del medio: temas
 * ==================================================================== */

static Topic *
topic_by_root(MainWin *mw, const char *root)
{
    guint i;
    for (i = 0; mw->topics && root && i < mw->topics->len; i++)
        if (!strcmp(((Topic *) mw->topics->pdata[i])->root_id, root))
            return mw->topics->pdata[i];
    return NULL;
}

static int
topic_unread(MainWin *mw, const Topic *t)
{
    Newsrc *nr = newsrc_get(mw->cur_server);
    guint   i;
    int     n = 0;
    for (i = 0; i < t->tree->len; i++)
        if (!newsrc_is_read(nr, mw->cur_group, ((TPost *) t->tree->pdata[i])->ov->number))
            n++;
    return n;
}

#define fold otter_fold

static const char *
cached_text(MainWin *mw, const char *msgid)
{
    const char *t = g_hash_table_lookup(mw->text_cache, msgid);
    if (!t) {
        GBytes *b = store_load_article(mw->cur_server, msgid);
        char   *f = g_strdup("");
        if (b) {
            gsize    len;
            Article *a = article_parse(g_bytes_get_data(b, &len), g_bytes_get_size(b));
            g_free(f);
            f = fold(a->body);
            article_free(a);
            g_bytes_unref(b);
        }
        g_hash_table_insert(mw->text_cache, g_strdup(msgid), f);
        t = f;
    }
    return t;
}

static gboolean
topic_matches(MainWin *mw, const Topic *t, const char *q)
{
    guint i;
    if (!q || !*q)
        return TRUE;
    for (i = 0; i < t->tree->len; i++) {
        Overview *o = ((TPost *) t->tree->pdata[i])->ov;
        char     *h = NULL;
        gboolean  hit;
        switch (prefs.search_field) {
        case 0:  h = fold(o->subject); break;
        case 1:  h = fold(o->from); break;
        default: h = NULL; break;
        }
        hit = h ? strstr(h, q) != NULL : strstr(cached_text(mw, o->msgid), q) != NULL;
        g_free(h);
        if (hit)
            return TRUE;
    }
    return FALSE;
}

static void
set_topic_row(MainWin *mw, GtkTreeIter *it, const Topic *t)
{
    int   unread = topic_unread(mw, t), replies = (int) t->tree->len - 1;
    char *last = otter_short_date(t->last);
    char *news = unread ? g_strdup_printf("%d", unread) : g_strdup("");
    char *tip = is_feeds(mw->cur_server)
        ? g_markup_printf_escaped("<b>%s</b>\n%s", t->subject, t->starter->from)
        : g_markup_printf_escaped(ngettext("<b>%s</b>\nStarted by %s · %u message",
                                           "<b>%s</b>\nStarted by %s · %u messages",
                                           t->tree->len),
                                  t->subject, t->starter->from, t->tree->len);
    char *resp = replies == 0 ? g_strdup(_("no replies"))
               : g_strdup_printf(ngettext("%d reply", "%d replies", replies), replies);
    /* dos líneas, como en un foro: el asunto y debajo autor, respuestas y fecha
     * (en un canal no hay respuestas: autor y fecha) */
    char *markup = is_feeds(mw->cur_server) && replies == 0
        ? g_markup_printf_escaped(
            unread ? "<b>%s</b>\n<span size=\"small\" foreground=\"#6B7385\">%s · %s</span>"
                   : "%s\n<span size=\"small\" foreground=\"#6B7385\">%s · %s</span>",
            t->subject, t->starter->author, last)
        : g_markup_printf_escaped(
            unread ? "<b>%s</b>\n<span size=\"small\" foreground=\"#6B7385\">%s · %s · %s</span>"
                   : "%s\n<span size=\"small\" foreground=\"#6B7385\">%s · %s · %s</span>",
            t->subject, t->starter->author, resp, last);

    gtk_list_store_set(mw->tstore, it,
                       T_MARKUP, markup,
                       T_SUBJECT, t->subject,
                       T_NEW, news,
                       T_LAST_SORT, t->last,
                       T_UNREAD, unread,
                       T_ROOT, t->root_id,
                       T_TOOLTIP, tip, -1);
    g_free(markup);
    g_free(resp);
    g_free(last);
    g_free(news);
    g_free(tip);
}

static char *
selected_root(MainWin *mw)
{
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->tview));
    GtkTreeModel     *m;
    GtkTreeIter       it;
    char             *root = NULL;
    if (gtk_tree_selection_get_selected(sel, &m, &it))
        gtk_tree_model_get(m, &it, T_ROOT, &root, -1);
    return root;
}

/* «tilde.astronomia  2 temas, 1 con mensajes nuevos» arriba de la lista */
static void
update_topics_title(MainWin *mw)
{
    const char *q = gtk_entry_get_text(GTK_ENTRY(mw->search));
    guint       i, shown, unread_topics = 0;

    if (!mw->cur_group) {
        gtk_label_set_markup(GTK_LABEL(mw->topics_title), _("<b>Topics</b>"));
        return;
    }
    shown = gtk_tree_model_iter_n_children(GTK_TREE_MODEL(mw->tstore), NULL);
    for (i = 0; mw->topics && i < mw->topics->len; i++)
        if (topic_unread(mw, mw->topics->pdata[i]))
            unread_topics++;
    {
        gboolean feed = is_feeds(mw->cur_server);
        char *esc = g_markup_escape_text(group_label(mw->cur_server, mw->cur_group), -1);
        char *count = feed
            ? g_strdup_printf(ngettext("%u entry", "%u entries", shown), shown)
            : g_strdup_printf(ngettext("%u topic", "%u topics", shown), shown);
        char *rest = feed
            ? g_strdup_printf(_("%u unread"), unread_topics)
            : g_strdup_printf(_("%u with new messages"), unread_topics);
        char *t = g_strdup_printf("<b>%s</b>  <span size=\"small\" foreground=\"#6B7385\">"
                                  "%s%s, %s</span>", esc, count,
                                  *q || prefs.unread_only ? _(" shown") : "", rest);
        gtk_label_set_markup(GTK_LABEL(mw->topics_title), t);
        g_free(t);
        g_free(count);
        g_free(rest);
        g_free(esc);
    }
}

/* Rehace la lista con los temas que pasan el filtro */
static void
fill_topics(MainWin *mw, const char *keep_root)
{
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->tview));
    char             *q = fold(gtk_entry_get_text(GTK_ENTRY(mw->search)));
    guint             i, shown = 0, unread_topics = 0;
    GtkTreeIter       it, keep;
    gboolean          have_keep = FALSE;

    g_strstrip(q);
    mw->filling = TRUE;
    gtk_list_store_clear(mw->tstore);
    for (i = 0; mw->topics && i < mw->topics->len; i++) {
        Topic *t = mw->topics->pdata[i];
        int    unread = topic_unread(mw, t);
        gboolean is_keep = keep_root && !strcmp(keep_root, t->root_id);
        if (unread)
            unread_topics++;
        if (prefs.unread_only && !unread && !is_keep)
            continue;
        if (!topic_matches(mw, t, q) && !is_keep)
            continue;
        gtk_list_store_append(mw->tstore, &it);
        set_topic_row(mw, &it, t);
        if (is_keep) {
            keep = it;
            have_keep = TRUE;
        }
        shown++;
    }
    if (have_keep)
        gtk_tree_selection_select_iter(sel, &keep);
    mw->filling = FALSE;

    update_topics_title(mw);
    g_free(q);
}

static void
free_topics(MainWin *mw)
{
    if (mw->topics)
        g_ptr_array_free(mw->topics, TRUE);
    if (mw->overviews)
        g_ptr_array_free(mw->overviews, TRUE);
    mw->topics = mw->overviews = NULL;
    g_hash_table_remove_all(mw->text_cache);
}

static void
mark_topic(MainWin *mw, const Topic *t, gboolean read)
{
    Newsrc *nr = newsrc_get(mw->cur_server);
    guint   i;
    for (i = 0; i < t->tree->len; i++)
        newsrc_mark(nr, mw->cur_group, ((TPost *) t->tree->pdata[i])->ov->number, read);
}

/* Message-IDs del tema que no están leídos (no copia las claves) */
static GHashTable *
unread_set(MainWin *mw, const Topic *t)
{
    Newsrc     *nr = newsrc_get(mw->cur_server);
    GHashTable *h = g_hash_table_new(g_str_hash, g_str_equal);
    guint       i;
    for (i = 0; i < t->tree->len; i++) {
        Overview *o = ((TPost *) t->tree->pdata[i])->ov;
        if (!newsrc_is_read(nr, mw->cur_group, o->number))
            g_hash_table_add(h, o->msgid);
    }
    return h;
}

/* Lee los encabezados en caché del grupo actual y arma los temas */
static void
load_topics(MainWin *mw, gboolean keep_selection)
{
    char *keep = keep_selection ? selected_root(mw) : NULL;

    free_topics(mw);
    if (mw->cur_server && mw->cur_group) {
        mw->overviews = store_load_over(mw->cur_server, mw->cur_group);
        mw->topics = threader_build(mw->overviews);
    }
    /* si el tema abierto recibió respuestas, se agregan a la vista */
    if (keep_selection && threadview_root(mw->tv) &&
        !g_strcmp0(threadview_server(mw->tv), mw->cur_server)) {
        Topic *t = topic_by_root(mw, threadview_root(mw->tv));
        if (t) {
            GHashTable *is_new = unread_set(mw, t);
            threadview_update(mw->tv, t, is_new);
            g_hash_table_destroy(is_new);
            mark_topic(mw, t, TRUE);
        }
    }
    fill_topics(mw, keep);
    g_free(keep);
}

static void
update_selected_row(MainWin *mw)
{
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->tview));
    GtkTreeModel     *m;
    GtkTreeIter       it;
    char             *root;
    Topic            *t;

    if (!gtk_tree_selection_get_selected(sel, &m, &it))
        return;
    gtk_tree_model_get(m, &it, T_ROOT, &root, -1);
    t = topic_by_root(mw, root);
    if (t)
        set_topic_row(mw, &it, t);
    g_free(root);
    update_topics_title(mw);
}

static void
on_topic_changed(GtkTreeSelection *sel, MainWin *mw)
{
    GtkTreeModel *m;
    GtkTreeIter   it;
    char         *root;
    Topic        *t;
    GHashTable   *is_new;

    if (mw->filling)
        return;
    if (!gtk_tree_selection_get_selected(sel, &m, &it)) {
        update_actions(mw);
        return;
    }
    gtk_tree_model_get(m, &it, T_ROOT, &root, -1);
    t = topic_by_root(mw, root);
    g_free(root);
    if (!t)
        return;
    if (!g_strcmp0(threadview_root(mw->tv), t->root_id) &&
        !g_strcmp0(threadview_server(mw->tv), mw->cur_server))
        return;     /* ya está abierto */

    is_new = unread_set(mw, t);
    threadview_show(mw->tv, mw->cur_server, mw->cur_group, t, is_new);
    g_hash_table_destroy(is_new);

    /* como en un foro: abrir el tema lo da por leído */
    mark_topic(mw, t, TRUE);
    update_selected_row(mw);
    refresh_group_counts(mw, mw->cur_server, mw->cur_group);
    update_actions(mw);
}

/* ====================================================================
 * Selección de grupo
 * ==================================================================== */

static void
open_group(MainWin *mw, const char *sid, const char *group)
{
    gboolean same = !g_strcmp0(sid, mw->cur_server) && !g_strcmp0(group, mw->cur_group);

    g_free(mw->cur_server);
    g_free(mw->cur_group);
    mw->cur_server = g_strdup(sid);
    mw->cur_group = g_strdup(group);
    g_free(prefs.last_server);
    g_free(prefs.last_group);
    prefs.last_server = g_strdup(sid);
    prefs.last_group = g_strdup(group);

    if (!same) {
        gtk_entry_set_text(GTK_ENTRY(mw->search), "");
        load_topics(mw, FALSE);
    }
    if (is_feeds(sid)) {
        FeedConf *f = feeds_find(group);
        if (f) {
            if (!same)
                threadview_clear(mw->tv, mw->topics && mw->topics->len
                                 ? _("Choose an entry from the list.")
                                 : _("Downloading the feed…"));
            sync_feed(f->id, f->url, f->title);
        } else {
            threadview_clear(mw->tv,
                _("RSS and Atom feeds\n\nNews from sites, blogs and forums "
                  "that have a feed are read here just like the groups: "
                  "each entry is a topic.\n\nTo add one: right click on "
                  "“RSS Feeds” → “Add Feed…” (the address of the feed or "
                  "of the page that announces it will do). An OPML list "
                  "can also be imported from the File menu."));
        }
    } else if (group) {
        Server *s = servers_find(sid);
        if (!same)
            threadview_clear(mw->tv, mw->topics && mw->topics->len
                             ? _("Choose a topic from the list.")
                             : _("Downloading the group's headers…"));
        if (s) {
            if (!sync_running(sid))
                start_server(mw, s);
            sync_group(sid, group, prefs.initial_articles);
        }
    } else {
        Server *s = servers_find(sid);
        char   *t = g_strdup_printf(_("%s\n\nChoose a group on the left, "
                                      "or subscribe to more with the "
                                      "“Groups” button."), s ? server_label(s) : "");
        threadview_clear(mw->tv, t);
        g_free(t);
    }
    update_actions(mw);
}

static void
on_group_changed(GtkTreeSelection *sel, MainWin *mw)
{
    GtkTreeModel *m;
    GtkTreeIter   it;
    char         *sid, *group;

    if (mw->filling || !gtk_tree_selection_get_selected(sel, &m, &it))
        return;
    gtk_tree_model_get(m, &it, G_SERVER, &sid, G_GROUP, &group, -1);
    open_group(mw, sid, group);
    g_free(sid);
    g_free(group);
}

/* ====================================================================
 * Contraseñas y certificados
 * ==================================================================== */

static gboolean
ask_password(MainWin *mw, Server *s, const char *why)
{
    GtkWidget *d, *box, *lbl, *entry, *remember;
    char      *t;
    gboolean   ok;

    d = gtk_dialog_new_with_buttons(_("Password"), GTK_WINDOW(mw->window), GTK_DIALOG_MODAL,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_OK);
    box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), box, TRUE, TRUE, 0);
    t = g_markup_printf_escaped(_("<b>Password of %s on %s</b>\n%s"), s->user, s->host,
                                why ? why : "");
    lbl = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(lbl), t);
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
    g_free(t);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    entry = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(entry), FALSE);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    remember = gtk_check_button_new_with_mnemonic(_("_Remember the password"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(remember), s->remember_password);
    gtk_box_pack_start(GTK_BOX(box), remember, FALSE, FALSE, 0);
    gtk_widget_show_all(d);

    ok = gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK;
    if (ok) {
        const char *pw = gtk_entry_get_text(GTK_ENTRY(entry));
        g_hash_table_replace(mw->session_pw, g_strdup(s->id), g_strdup(pw));
        s->remember_password = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(remember));
        g_free(s->password);
        s->password = s->remember_password ? g_strdup(pw) : NULL;
        servers_save(NULL);
    }
    gtk_widget_destroy(d);
    return ok;
}

static void
on_auth_error(MainWin *mw, const SyncEvent *ev)
{
    Server *s = servers_find(ev->server);
    if (!s || g_hash_table_contains(mw->asking, s->id))
        return;
    g_hash_table_add(mw->asking, g_strdup(s->id));
    set_status(mw, "%s: %s", server_label(s), ev->text);
    if (ask_password(mw, s, g_strcmp0(ev->text, _("The password is missing")) ? ev->text : NULL)) {
        start_server(mw, s);
        sync_subscribed(mw, s);
    }
    g_hash_table_remove(mw->asking, s->id);
}

static void
on_cert_error(MainWin *mw, const SyncEvent *ev)
{
    Server    *s = servers_find(ev->server);
    GtkWidget *d;
    char      *fpr;
    int        r;

    if (!s || g_hash_table_contains(mw->asking, s->id))
        return;
    g_hash_table_add(mw->asking, g_strdup(s->id));
    fpr = otter_pretty_fingerprint(ev->cert_fpr);
    d = gtk_message_dialog_new(GTK_WINDOW(mw->window), GTK_DIALOG_MODAL,
                               GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                               _("The certificate of %s is not trusted"), s->host);
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        _("%s\nSHA-256 fingerprint:\n%s\n\nIf the server is trustworthy "
          "(for example, a tilde server with a self-signed certificate) "
          "you can accept this particular certificate. If it changes, "
          "OtterNews will ask again."),
        ev->cert_info ? ev->cert_info : "", fpr);
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           _("_Accept This Certificate"), GTK_RESPONSE_ACCEPT, NULL);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    g_free(fpr);
    if (r == GTK_RESPONSE_ACCEPT) {
        g_free(s->tls_fpr);
        s->tls_fpr = g_strdup(ev->cert_fpr);
        servers_save(NULL);
        start_server(mw, s);
        sync_subscribed(mw, s);
    } else {
        set_status(mw, _("%s: connection cancelled (untrusted certificate)"), server_label(s));
    }
    g_hash_table_remove(mw->asking, s->id);
}

/* ====================================================================
 * Eventos de la red
 * ==================================================================== */

/* Lo que publicamos no cuenta como nuevo */
static void
mark_own_posts(const char *sid, const char *group, gint64 from, const char *email)
{
    GPtrArray *ov = store_load_over(sid, group);
    Newsrc    *nr = newsrc_get(sid);
    guint      i;
    for (i = 0; i < ov->len; i++) {
        Overview *o = ov->pdata[i];
        char     *addr;
        if (o->number < from)
            continue;
        addr = mime_address(o->from);
        if (!g_ascii_strcasecmp(addr, email))
            newsrc_mark(nr, group, o->number, TRUE);
        g_free(addr);
    }
    g_ptr_array_free(ov, TRUE);
}

static void
on_sync_event(const SyncEvent *ev, gpointer data)
{
    MainWin *mw = data;
    Server  *s = servers_find(ev->server);
    const char *label = s ? server_label(s)
                      : is_feeds(ev->server) ? _("RSS Feeds") : ev->server;

    switch (ev->type) {
    case SYNC_EV_STATUS:
        set_status(mw, "%s: %s", label, ev->text);
        break;
    case SYNC_EV_CONNECTED:
        set_status(mw, _("%s: connected"), label);
        break;
    case SYNC_EV_ERROR:
        if (ev->group)
            set_status(mw, "%s, %s: %s", label, group_label(ev->server, ev->group), ev->text);
        else
            set_status(mw, "%s: %s", label, ev->text);
        if (ev->group && !g_strcmp0(ev->server, mw->cur_server) &&
            !g_strcmp0(ev->group, mw->cur_group) && (!mw->topics || !mw->topics->len))
            threadview_clear(mw->tv, ev->text);
        break;
    case SYNC_EV_AUTH_ERROR:
        on_auth_error(mw, ev);
        break;
    case SYNC_EV_CERT_ERROR:
        on_cert_error(mw, ev);
        break;
    case SYNC_EV_SECURITY:
        if (s) {
            s->security = ev->sec;
            servers_save(NULL);
            set_status(mw, _("%s: port %d uses STARTTLS; the settings were corrected"),
                       label, s->port);
        }
        break;
    case SYNC_EV_GROUPLIST:
        set_status(mw, _("%s: list of %lld groups up to date"), label, (long long) ev->count);
        break;
    case SYNC_EV_GROUP: {
        Newsrc *nr = newsrc_get(ev->server);
        if (is_feeds(ev->server)) {
            /* el canal dice cómo se llama y cuál es su sitio */
            FeedConf *f = feeds_find(ev->group);
            gboolean  changed = FALSE;
            if (f && f->title_auto && ev->text && *ev->text && g_strcmp0(f->title, ev->text)) {
                g_free(f->title);
                f->title = g_strdup(ev->text);
                changed = TRUE;
            }
            if (f && ev->msgid && *ev->msgid && g_strcmp0(f->site, ev->msgid)) {
                g_free(f->site);
                f->site = g_strdup(ev->msgid);
                changed = TRUE;
            }
            if (changed) {
                feeds_save(NULL);
                if (!g_strcmp0(ev->group, mw->cur_group) && is_feeds(mw->cur_server))
                    fill_topics(mw, threadview_root(mw->tv));
            }
        }
        char   *key = g_strconcat(ev->server, "\n", ev->group, NULL);
        /* la primera vez solo se bajan los últimos: lo anterior cuenta como leído */
        if (ev->first_time && !newsrc_has_marks(nr, ev->group) && ev->start > 1)
            newsrc_mark_range(nr, ev->group, 1, ev->start - 1, TRUE);
        if (ev->low > 1)
            newsrc_mark_range(nr, ev->group, 1, ev->low - 1, TRUE);  /* ya expiraron */
        if (g_hash_table_remove(mw->own_posts, key) && s && s->email && ev->count > 0)
            mark_own_posts(ev->server, ev->group, ev->start, s->email);
        g_free(key);
        if (!g_strcmp0(ev->server, mw->cur_server) && !g_strcmp0(ev->group, mw->cur_group)) {
            gboolean had = mw->topics && mw->topics->len;
            if (ev->count > 0 || !had)
                load_topics(mw, TRUE);
            if (!threadview_root(mw->tv))
                threadview_clear(mw->tv, mw->topics && mw->topics->len
                                 ? (is_feeds(ev->server) ? _("Choose an entry from the list.")
                                                         : _("Choose a topic from the list."))
                                 : (is_feeds(ev->server) ? _("This feed has no entries.")
                                                         : _("This group has no messages yet.")));
        }
        refresh_group_counts(mw, ev->server, ev->group);
        if (ev->count > 0) {
            char *n = is_feeds(ev->server)
                ? g_strdup_printf(ngettext("%lld new entry in %s", "%lld new entries in %s",
                                           ev->count), (long long) ev->count,
                                  group_label(ev->server, ev->group))
                : g_strdup_printf(ngettext("%lld new message in %s", "%lld new messages in %s",
                                           ev->count), (long long) ev->count,
                                  group_label(ev->server, ev->group));
            set_status(mw, "%s: %s", label, n);
            g_free(n);
        }
        /* un grupo que se baja entero: ahora los mensajes de los encabezados nuevos */
        if (!is_feeds(ev->server) && offline_get(ev->server, ev->group))
            sync_bodies(ev->server, ev->group);
        break;
    }
    case SYNC_EV_BODIES: {
        char *t = g_strdup_printf(ngettext("%s: %lld message downloaded, the whole group can "
                                           "be read offline",
                                           "%s: %lld messages downloaded, the whole group can "
                                           "be read offline", ev->count),
                                  ev->group, (long long) ev->count);
        if (ev->high > 0) {
            char *t2 = g_strdup_printf(ngettext("%s (%lld is no longer on the server)",
                                                "%s (%lld are no longer on the server)",
                                                ev->high), t, (long long) ev->high);
            g_free(t);
            t = t2;
        }
        if (ev->count > 0) {      /* sin nada nuevo no hace falta avisar */
            set_status(mw, "%s: %s", label, t);
            mw->bodies_shown = g_get_monotonic_time();
        }
        g_free(t);
        break;
    }
    case SYNC_EV_ARTICLE:
        threadview_article_event(mw->tv, ev->server, ev->msgid, ev->ok, ev->text);
        if (!ev->ok)
            set_status(mw, "%s: %s", label, ev->text);
        break;
    case SYNC_EV_POSTED:
        break;     /* lo atiende la ventana de redacción */
    case SYNC_EV_IDLE:
        /* si hubo un error, que siga a la vista; lo mismo el aviso de un
         * grupo que se terminó de bajar */
        if (ev->ok && g_get_monotonic_time() - mw->bodies_shown > 8 * G_USEC_PER_SEC)
            set_status(mw, _("%s: up to date"), label);
        break;
    }
}

/* ====================================================================
 * Acciones
 * ==================================================================== */

static void
update_actions(MainWin *mw)
{
    gboolean has_group = mw->cur_group != NULL;
    gboolean has_topic = threadview_current(mw->tv) != NULL;
    gboolean feed = is_feeds(mw->cur_server);
    /* en un canal no se escribe: «Responder» abre la entrada en el navegador */
    gtk_widget_set_sensitive(mw->tb_new, has_group && !feed);
    gtk_widget_set_sensitive(mw->mi_new, has_group && !feed);
    gtk_widget_set_sensitive(mw->tb_reply, has_topic);
    gtk_widget_set_sensitive(mw->mi_reply, has_topic);
    gtk_tool_button_set_label(GTK_TOOL_BUTTON(mw->tb_reply), feed ? _("Open") : _("Reply"));
    gtk_tool_button_set_stock_id(GTK_TOOL_BUTTON(mw->tb_reply),
                                 feed ? GTK_STOCK_JUMP_TO : OTTER_STOCK_REPLY);
    gtk_widget_set_tooltip_text(mw->tb_reply, feed
        ? _("Open the entry in the browser (Ctrl+R)")
        : _("Reply to the selected message, or to the last one of the topic (Ctrl+R)"));
    gtk_widget_set_sensitive(mw->tb_read, has_group);
}

static void
on_refresh(GtkWidget *w, MainWin *mw)
{
    if (!servers_get()->len && !feeds_get()->len) {
        set_status(mw, _("There are no servers or feeds: add one in the Edit menu."));
        return;
    }
    sync_all(mw);
    set_status(mw, _("Checking for new messages…"));
}

static gboolean
on_refresh_timer(gpointer data)
{
    sync_all(data);
    return TRUE;
}

static void
restart_refresh_timer(MainWin *mw)
{
    if (mw->refresh_timer)
        g_source_remove(mw->refresh_timer);
    mw->refresh_timer = prefs.refresh_minutes > 0
        ? g_timeout_add_seconds(prefs.refresh_minutes * 60, on_refresh_timer, mw) : 0;
}

static void
after_post(const char *sid, const char *newsgroups, gpointer data)
{
    MainWin *mw = data;
    char   **v = g_strsplit(newsgroups, ",", -1);
    int      i;
    set_status(mw, _("Message posted to %s"), newsgroups);
    for (i = 0; v[i]; i++)
        if (*g_strstrip(v[i]) && newsrc_is_subscribed(newsrc_get(sid), v[i])) {
            g_hash_table_add(mw->own_posts, g_strconcat(sid, "\n", v[i], NULL));
            sync_group(sid, v[i], prefs.initial_articles);
        }
    g_strfreev(v);
}

static char
group_status(const char *sid, const char *group)
{
    GPtrArray *l = store_load_grouplist(sid);
    char       st = 'y';
    guint      i;
    for (i = 0; i < l->len; i++)
        if (!strcmp(((GroupInfo *) l->pdata[i])->name, group)) {
            st = ((GroupInfo *) l->pdata[i])->status;
            break;
        }
    g_ptr_array_free(l, TRUE);
    return st;
}

static const char *
status_note(char st)
{
    if (st == 'm')
        return _("This group is moderated: the message goes first to the "
                 "moderator and appears once approved.");
    if (st == 'n')
        return _("The server marks this group as read only: it will most "
                 "likely reject the message.");
    return NULL;
}

static void
on_new_topic(GtkWidget *w, MainWin *mw)
{
    Server     *s = cur_server(mw);
    ComposeInit ci = { 0 };
    if (!s || !mw->cur_group)
        return;
    ci.newsgroups = mw->cur_group;
    ci.note = status_note(group_status(s->id, mw->cur_group));
    compose_open(GTK_WINDOW(mw->window), s, &ci, after_post, mw);
}

static void
reply_to(MainWin *mw, const TvPost *p)
{
    Server      *s = servers_find(threadview_server(mw->tv));
    ComposeInit  ci = { 0 };
    const char  *ng = threadview_header(mw->tv, p->msgid, "Newsgroups");
    const char  *fu = threadview_header(mw->tv, p->msgid, "Followup-To");
    const char  *body = threadview_body(mw->tv, p->msgid);
    GPtrArray   *refs = g_ptr_array_new();
    char        *subject, *quote = NULL, *groups;
    int          i;

    if (!s)
        return;
    /* References: las del mensaje más el mensaje mismo (RFC 5537 §3.4.4) */
    for (i = 0; p->refs && p->refs[i]; i++)
        g_ptr_array_add(refs, p->refs[i]);
    g_ptr_array_add(refs, p->msgid);
    g_ptr_array_add(refs, NULL);

    {
        char    *fus = fu ? g_strstrip(g_strdup(fu)) : NULL;
        gboolean poster = fus && !g_ascii_strcasecmp(fus, "poster");
        if (fus && *fus && !poster) {
            groups = g_strdup(fus);
        } else {
            groups = g_strdup(ng && *ng ? ng : mw->cur_group);
            if (poster)
                ci.note = _("The author asked for replies by email "
                            "(“Followup-To: poster”). OtterNews does not "
                            "send email: if you post, the reply goes to "
                            "the group.");
        }
        g_free(fus);
    }
    {
        char *stripped = mime_strip_re(p->subject);
        subject = g_strdup_printf("Re: %s", stripped);
        g_free(stripped);
    }
    if (body)
        quote = mime_quote_reply(p->author, body);
    else
        ci.note = _("The message has not finished downloading: the reply "
                    "starts without a quote.");
    if (!ci.note) {
        char **v = g_strsplit(groups, ",", 2);
        ci.note = status_note(group_status(s->id, g_strstrip(v[0])));
        g_strfreev(v);
    }
    ci.newsgroups = groups;
    ci.subject = subject;
    ci.refs = (char **) refs->pdata;
    ci.quote = quote;
    compose_open(GTK_WINDOW(mw->window), s, &ci, after_post, mw);
    g_ptr_array_free(refs, TRUE);
    g_free(subject);
    g_free(quote);
    g_free(groups);
}

static void
on_reply_link(ThreadView *tv, const TvPost *p, gpointer data)
{
    reply_to(data, p);
}

static void
open_link(MainWin *mw, const char *uri)
{
    GError *e = NULL;
    if (!uri || !*uri) {
        set_status(mw, _("This entry has no link"));
        return;
    }
    if (otter_open_uri(mw->window, uri, &e))
        set_status(mw, _("Opening %s"), uri);
    else
        info_box(mw, GTK_MESSAGE_WARNING, _("Could not open the browser"), e ? e->message : uri);
    g_clear_error(&e);
}

static void
on_reply(GtkWidget *w, MainWin *mw)
{
    const TvPost *p = threadview_current(mw->tv);
    if (!p)
        return;
    if (is_feeds(threadview_server(mw->tv)))
        open_link(mw, threadview_header(mw->tv, p->msgid, "X-Link"));
    else
        reply_to(mw, p);
}

static void
on_mark_group_read(GtkWidget *w, MainWin *mw)
{
    gint64 lo, hi;
    if (!mw->cur_group)
        return;
    if (store_get_range(mw->cur_server, mw->cur_group, &lo, &hi))
        newsrc_mark_range(newsrc_get(mw->cur_server), mw->cur_group, 1, hi, TRUE);
    else if (mw->topics) {
        guint i;
        for (i = 0; i < mw->topics->len; i++)
            mark_topic(mw, mw->topics->pdata[i], TRUE);
    }
    fill_topics(mw, threadview_root(mw->tv));
    refresh_group_counts(mw, mw->cur_server, mw->cur_group);
}

static void
on_mark_topic(GtkWidget *w, MainWin *mw)
{
    char    *root = selected_root(mw);
    Topic   *t = topic_by_root(mw, root);
    gboolean read = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(w), "leido"));
    if (t) {
        mark_topic(mw, t, read);
        update_selected_row(mw);
        refresh_group_counts(mw, mw->cur_server, mw->cur_group);
    }
    g_free(root);
}

static void
on_next_unread(GtkWidget *w, MainWin *mw)
{
    GtkTreeModel     *m = GTK_TREE_MODEL(mw->tstore);
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->tview));
    GtkTreeIter       it;
    gboolean          ok = gtk_tree_model_get_iter_first(m, &it);
    while (ok) {
        int unread;
        gtk_tree_model_get(m, &it, T_UNREAD, &unread, -1);
        if (unread > 0) {
            GtkTreePath *p = gtk_tree_model_get_path(m, &it);
            gtk_tree_selection_select_iter(sel, &it);
            gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(mw->tview), p, NULL, FALSE, 0, 0);
            gtk_tree_path_free(p);
            return;
        }
        ok = gtk_tree_model_iter_next(m, &it);
    }
    set_status(mw, _("No topics with new messages left in %s"),
               mw->cur_group ? mw->cur_group : _("this group"));
}

static void
on_groups_changed(const char *sid, const char *group, gboolean subscribed, gpointer data)
{
    MainWin *mw = data;
    Server  *s = servers_find(sid);
    fill_tree(mw);
    if (subscribed && s) {
        if (!sync_running(sid))
            start_server(mw, s);
        sync_group(sid, group, prefs.initial_articles);
    }
}

static void
on_groups(GtkWidget *w, MainWin *mw)
{
    Server *s = cur_server(mw);
    if (!s && servers_get()->len)
        s = servers_get()->pdata[0];
    if (!s) {
        Server *n = serverdlg_add(GTK_WINDOW(mw->window));
        if (!n)
            return;
        fill_tree(mw);
        start_server(mw, n);
        s = n;
    }
    groupsdlg_open(GTK_WINDOW(mw->window), s, on_groups_changed, mw);
}

static void
on_servers_changed(const char *removed, gpointer data)
{
    MainWin   *mw = data;
    GPtrArray *a = servers_get();
    guint      i;

    if (removed) {
        sync_stop(removed);
        newsrc_forget(removed);
        store_forget_server(removed);
        offline_forget_server(removed);
        offline_save(NULL);
        g_hash_table_remove(mw->session_pw, removed);
        if (!g_strcmp0(removed, mw->cur_server)) {
            g_free(mw->cur_server);
            g_free(mw->cur_group);
            mw->cur_server = mw->cur_group = NULL;
            free_topics(mw);
            fill_topics(mw, NULL);
            threadview_clear(mw->tv, NULL);
        }
    }
    for (i = 0; i < a->len; i++)
        start_server(mw, a->pdata[i]);   /* datos nuevos al hilo */
    fill_tree(mw);
    update_actions(mw);
}

static void
on_servers(GtkWidget *w, MainWin *mw)
{
    serverdlg_list(GTK_WINDOW(mw->window), on_servers_changed, mw);
}

static void
on_add_server(GtkWidget *w, MainWin *mw)
{
    Server *s = serverdlg_add(GTK_WINDOW(mw->window));
    if (s) {
        start_server(mw, s);
        fill_tree(mw);
        groupsdlg_open(GTK_WINDOW(mw->window), s, on_groups_changed, mw);
    }
}

/* ---------- respaldo ---------- */

static void save_geometry(MainWin *mw);

static void
info_box(MainWin *mw, GtkMessageType type, const char *primary, const char *secondary)
{
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(mw->window), GTK_DIALOG_MODAL, type,
                                          GTK_BUTTONS_CLOSE, "%s", primary);
    if (secondary)
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", secondary);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

static void
on_export(GtkWidget *w, MainWin *mw)
{
    GtkWidget *fc, *pw;
    GDateTime *now = g_date_time_new_now_local();
    char      *name = g_date_time_format(now, _("otternews-backup-%Y-%m-%d.conf"));

    g_date_time_unref(now);
    if (!servers_get()->len && !feeds_get()->len) {
        info_box(mw, GTK_MESSAGE_INFO, _("There is nothing to export yet"),
                 _("First add a server or a feed."));
        g_free(name);
        return;
    }
    fc = gtk_file_chooser_dialog_new(_("Export Settings"), GTK_WINDOW(mw->window),
                                     GTK_FILE_CHOOSER_ACTION_SAVE,
                                     GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                     GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), g_get_home_dir());
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), name);
    pw = gtk_check_button_new_with_mnemonic(
        _("Include the _passwords (they stay in plain text inside the file)"));
    gtk_file_chooser_set_extra_widget(GTK_FILE_CHOOSER(fc), pw);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char    *path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        gboolean with_pw = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(pw));
        GError  *err = NULL;
        gtk_widget_hide(fc);
        save_geometry(mw);
        prefs_save();
        if (backup_export(path, with_pw, &err)) {
            guint ns = servers_get()->len, nf = feeds_get()->len;
            char *srv = g_strdup_printf(ngettext("%u server", "%u servers", ns), ns);
            char *fd = g_strdup_printf(ngettext("%u RSS feed", "%u RSS feeds", nf), nf);
            char *t = g_strdup_printf(with_pw
                ? _("Saved %s with their identities, subscriptions and read marks, %s and "
                    "the preferences, with the passwords.\n\n%s")
                : _("Saved %s with their identities, subscriptions and read marks, %s and "
                    "the preferences (without passwords).\n\n%s"), srv, fd, path);
            info_box(mw, GTK_MESSAGE_INFO, _("Settings exported"), t);
            g_free(t);
            g_free(srv);
            g_free(fd);
        } else {
            info_box(mw, GTK_MESSAGE_ERROR, _("Could not export"), err->message);
            g_error_free(err);
        }
        g_free(path);
    }
    gtk_widget_destroy(fc);
    g_free(name);
}

static void apply_view_prefs(MainWin *mw);

static void
on_import(GtkWidget *w, MainWin *mw)
{
    GtkWidget     *fc, *d, *with_prefs;
    GtkFileFilter *f;
    char          *path = NULL;
    BackupInfo     info;
    GError        *err = NULL;
    guint          added, updated;
    int            r;

    fc = gtk_file_chooser_dialog_new(_("Import Settings"), GTK_WINDOW(mw->window),
                                     GTK_FILE_CHOOSER_ACTION_OPEN,
                                     GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                     GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), g_get_home_dir());
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("OtterNews backups (*.conf)"));
    gtk_file_filter_add_pattern(f, "*.conf");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
    f = gtk_file_filter_new();
    gtk_file_filter_set_name(f, _("All files"));
    gtk_file_filter_add_pattern(f, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), f);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT)
        path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!path)
        return;

    if (!backup_peek(path, &info, &err)) {
        info_box(mw, GTK_MESSAGE_ERROR, _("Could not read the backup"), err->message);
        g_error_free(err);
        g_free(path);
        return;
    }
    d = gtk_message_dialog_new(GTK_WINDOW(mw->window), GTK_DIALOG_MODAL,
                               GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                               _("Import this backup?"));
    {
        char *when = info.date ? g_strdup_printf(_("Backup from %s"), info.date)
                               : g_strdup(_("Backup"));
        char *srv = g_strdup_printf(ngettext("%u server", "%u servers", info.servers),
                                    info.servers);
        char *fd = g_strdup_printf(ngettext("%u RSS feed", "%u RSS feeds", info.feeds),
                                   info.feeds);
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            _("%s with %s and %s, %s.\n\nNothing is deleted: the servers you already have "
              "(same server, port and user) are updated, the others are added, and the "
              "subscriptions and read marks are merged with the ones you had."),
            when, srv, fd, info.passwords ? _("with passwords") : _("without passwords"));
        g_free(when);
        g_free(srv);
        g_free(fd);
    }
    with_prefs = gtk_check_button_new_with_mnemonic(_("Also use its "
                                                      "_preferences (view, "
                                                      "network, writing)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(with_prefs), TRUE);
    gtk_box_pack_start(GTK_BOX(gtk_message_dialog_get_message_area(GTK_MESSAGE_DIALOG(d))),
                       with_prefs, FALSE, FALSE, 0);
    gtk_widget_show(with_prefs);
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           _("_Import"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    r = gtk_dialog_run(GTK_DIALOG(d));
    {
        gboolean use_prefs = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(with_prefs));
        gtk_widget_destroy(d);
        backup_info_clear(&info);
        if (r != GTK_RESPONSE_ACCEPT) {
            g_free(path);
            return;
        }
        if (!backup_import(path, use_prefs, &added, &updated, &err)) {
            info_box(mw, GTK_MESSAGE_ERROR, _("Could not import"), err->message);
            g_error_free(err);
            g_free(path);
            return;
        }
        if (use_prefs)
            apply_view_prefs(mw);
    }
    on_servers_changed(NULL, mw);
    sync_all(mw);
    restart_refresh_timer(mw);
    set_status(mw, _("Backup imported: new servers or feeds: %u; updated: %u"),
               added, updated);
    g_free(path);
}

static void
on_prefs(GtkWidget *w, MainWin *mw)
{
    GtkWidget *d, *t, *initial, *refresh, *days, *wrap, *l;
    d = gtk_dialog_new_with_buttons(_("Preferences"), GTK_WINDOW(mw->window), GTK_DIALOG_MODAL,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    t = gtk_table_new(4, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(t), 6);
    gtk_table_set_col_spacings(GTK_TABLE(t), 10);
    gtk_container_set_border_width(GTK_CONTAINER(t), 10);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(d))), t, TRUE, TRUE, 0);

    l = gtk_label_new(_("Articles to download the first time\na group is opened:"));
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 0, 1, GTK_FILL, 0, 0, 0);
    initial = gtk_spin_button_new_with_range(10, 100000, 50);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(initial), prefs.initial_articles);
    gtk_table_attach(GTK_TABLE(t), initial, 1, 2, 0, 1, GTK_FILL, 0, 0, 0);

    l = gtk_label_new(_("Check for new messages every\n(minutes, 0 = only by hand):"));
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 1, 2, GTK_FILL, 0, 0, 0);
    refresh = gtk_spin_button_new_with_range(0, 1440, 5);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(refresh), prefs.refresh_minutes);
    gtk_table_attach(GTK_TABLE(t), refresh, 1, 2, 1, 2, GTK_FILL, 0, 0, 0);

    l = gtk_label_new(_("Delete from the cache the messages not\nopened for (days, 0 = never):"));
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 1, 2, 3, GTK_FILL, 0, 0, 0);
    days = gtk_spin_button_new_with_range(0, 3650, 10);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(days), prefs.cache_days);
    gtk_table_attach(GTK_TABLE(t), days, 1, 2, 2, 3, GTK_FILL, 0, 0, 0);

    wrap = gtk_check_button_new_with_mnemonic(_("_Wrap messages at 72 columns when posting"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(wrap), prefs.wrap_compose);
    gtk_table_attach(GTK_TABLE(t), wrap, 0, 2, 3, 4, GTK_FILL, 0, 0, 0);

    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_OK) {
        prefs.initial_articles = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(initial));
        prefs.refresh_minutes = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(refresh));
        prefs.cache_days = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(days));
        prefs.wrap_compose = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(wrap));
        prefs_save();
        restart_refresh_timer(mw);
    }
    gtk_widget_destroy(d);
}

static void
on_view_mode(GtkCheckMenuItem *item, MainWin *mw)
{
    if (mw->syncing_menu || !gtk_check_menu_item_get_active(item))
        return;
    prefs.view = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(item), "modo"));
    threadview_set_mode(mw->tv, prefs.view);
    prefs_save();
}

static void
on_toggle_view(GtkWidget *w, MainWin *mw)
{
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mw->mi_view[!prefs.view]), TRUE);
}

static void
on_unread_only(GtkCheckMenuItem *item, MainWin *mw)
{
    if (mw->syncing_menu)
        return;
    prefs.unread_only = gtk_check_menu_item_get_active(item);
    fill_topics(mw, threadview_root(mw->tv));
    prefs_save();
}

static void
on_expand_quotes(GtkCheckMenuItem *item, MainWin *mw)
{
    if (mw->syncing_menu)
        return;
    prefs.expand_quotes = gtk_check_menu_item_get_active(item);
    threadview_set_expand_quotes(mw->tv, prefs.expand_quotes);
    prefs_save();
}

static void
on_monospace(GtkCheckMenuItem *item, MainWin *mw)
{
    if (mw->syncing_menu)
        return;
    prefs.monospace = gtk_check_menu_item_get_active(item);
    threadview_set_monospace(mw->tv, prefs.monospace);
    prefs_save();
}

/* Las preferencias cambiaron por afuera (respaldo): menús y vista al día */
static void
apply_view_prefs(MainWin *mw)
{
    mw->syncing_menu = TRUE;
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mw->mi_view[prefs.view]), TRUE);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mw->mi_unread_only), prefs.unread_only);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mw->mi_expand), prefs.expand_quotes);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mw->mi_mono), prefs.monospace);
    gtk_combo_box_set_active(GTK_COMBO_BOX(mw->search_in), prefs.search_field);
    mw->syncing_menu = FALSE;
    threadview_set_mode(mw->tv, prefs.view);
    threadview_set_expand_quotes(mw->tv, prefs.expand_quotes);
    threadview_set_monospace(mw->tv, prefs.monospace);
    fill_topics(mw, threadview_root(mw->tv));
}

/* ---------- buscar en el tema abierto ---------- */

static void
find_show(MainWin *mw, gboolean focus)
{
    gtk_widget_show(mw->findbar);
    if (focus) {
        gtk_widget_grab_focus(mw->find_entry);
        gtk_editable_select_region(GTK_EDITABLE(mw->find_entry), 0, -1);
    }
}

static void
find_hide(MainWin *mw)
{
    gtk_entry_set_text(GTK_ENTRY(mw->find_entry), "");
    gtk_widget_hide(mw->findbar);
    g_free(mw->find_synced);
    mw->find_synced = NULL;
}

static gboolean
find_now(gpointer data)
{
    MainWin *mw = data;
    mw->find_timer = 0;
    threadview_find(mw->tv, gtk_entry_get_text(GTK_ENTRY(mw->find_entry)));
    return FALSE;
}

static void
on_find_changed(GtkWidget *w, MainWin *mw)
{
    if (mw->find_timer)
        g_source_remove(mw->find_timer);
    mw->find_timer = g_timeout_add(200, find_now, mw);
}

/* La vista avisa: «3 de 12», o «sin coincidencias» en rojo */
static void
on_find_result(ThreadView *tv, int cur, int total, gpointer data)
{
    MainWin    *mw = data;
    const char *q = gtk_entry_get_text(GTK_ENTRY(mw->find_entry));
    gboolean    none = *q && total == 0 && threadview_root(tv);
    GdkColor    red;
    char       *t;

    if (!*q || !threadview_root(tv))
        t = g_strdup("");
    else if (!total)
        t = g_strdup(_("no matches"));
    else if (cur < 0)
        t = g_strdup_printf(ngettext("%d match", "%d matches", total), total);
    else
        /* TRANSLATORS: «3 de 12» coincidencias, en la barra de estado */
        t = g_strdup_printf(_("%d of %d"), cur + 1, total);
    gtk_label_set_text(GTK_LABEL(mw->find_count), t);
    g_free(t);
    gdk_color_parse("#F8D7DA", &red);
    gtk_widget_modify_base(mw->find_entry, GTK_STATE_NORMAL, none ? &red : NULL);
    gtk_widget_set_sensitive(mw->find_prev, total > 0);
    gtk_widget_set_sensitive(mw->find_next, total > 0);
}

static void
on_find_next(GtkWidget *w, MainWin *mw)
{
    if (mw->find_timer) {          /* todavía no se buscó lo último escrito */
        g_source_remove(mw->find_timer);
        find_now(mw);
        return;
    }
    if (!gtk_widget_get_visible(mw->findbar)) {
        find_show(mw, TRUE);
        return;
    }
    threadview_find_step(mw->tv, +1);
}

static void
on_find_prev(GtkWidget *w, MainWin *mw)
{
    if (mw->find_timer) {
        g_source_remove(mw->find_timer);
        find_now(mw);
    }
    threadview_find_step(mw->tv, -1);
}

static void
on_find_close(GtkWidget *w, MainWin *mw)
{
    find_hide(mw);
    if (mw->find_timer) {
        g_source_remove(mw->find_timer);
        mw->find_timer = 0;
    }
    threadview_find(mw->tv, NULL);
}

static gboolean
on_find_key(GtkWidget *w, GdkEventKey *ev, MainWin *mw)
{
    if (ev->keyval == GDK_KEY_Escape) {
        on_find_close(w, mw);
        gtk_widget_grab_focus(gtk_bin_get_child(GTK_BIN(threadview_widget(mw->tv))));
        return TRUE;
    }
    if (ev->keyval == GDK_KEY_Return || ev->keyval == GDK_KEY_KP_Enter) {
        if (ev->state & GDK_SHIFT_MASK)
            on_find_prev(w, mw);
        else
            on_find_next(w, mw);
        return TRUE;
    }
    return FALSE;
}

static void
on_find_in_topic(GtkWidget *w, MainWin *mw)
{
    find_show(mw, TRUE);
}

/* Busca 'q' en el tema abierto (y en los que se abran) */
static void
find_set(MainWin *mw, const char *q)
{
    g_signal_handlers_block_by_func(mw->find_entry, on_find_changed, mw);
    gtk_entry_set_text(GTK_ENTRY(mw->find_entry), q);
    g_signal_handlers_unblock_by_func(mw->find_entry, on_find_changed, mw);
    if (mw->find_timer) {
        g_source_remove(mw->find_timer);
        mw->find_timer = 0;
    }
    if (*q)
        find_show(mw, FALSE);
    threadview_find(mw->tv, q);
}

static void
show_all_cb(GtkWidget *w, gpointer unused)
{
    gtk_widget_show_all(w);
}

static GtkWidget *
build_findbar(MainWin *mw)
{
    GtkWidget *box = gtk_hbox_new(FALSE, 2), *lbl, *b;

    lbl = gtk_label_new(_("Find in topic:"));
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 4);
    mw->find_entry = gtk_entry_new();
    gtk_entry_set_width_chars(GTK_ENTRY(mw->find_entry), 18);
    gtk_widget_set_tooltip_text(mw->find_entry,
        _("Find in the open topic (Ctrl+F). Enter or F3: next; Shift+Enter or "
          "Shift+F3: previous; Esc: close."));
    g_signal_connect(mw->find_entry, "changed", G_CALLBACK(on_find_changed), mw);
    g_signal_connect(mw->find_entry, "key-press-event", G_CALLBACK(on_find_key), mw);
    gtk_box_pack_start(GTK_BOX(box), mw->find_entry, FALSE, FALSE, 0);

    mw->find_prev = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(mw->find_prev), GTK_RELIEF_NONE);
    gtk_container_add(GTK_CONTAINER(mw->find_prev),
                      gtk_arrow_new(GTK_ARROW_LEFT, GTK_SHADOW_NONE));
    gtk_widget_set_tooltip_text(mw->find_prev, _("Previous match (Shift+F3)"));
    g_signal_connect(mw->find_prev, "clicked", G_CALLBACK(on_find_prev), mw);
    gtk_box_pack_start(GTK_BOX(box), mw->find_prev, FALSE, FALSE, 0);
    mw->find_next = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(mw->find_next), GTK_RELIEF_NONE);
    gtk_container_add(GTK_CONTAINER(mw->find_next),
                      gtk_arrow_new(GTK_ARROW_RIGHT, GTK_SHADOW_NONE));
    gtk_widget_set_tooltip_text(mw->find_next, _("Next match (F3)"));
    g_signal_connect(mw->find_next, "clicked", G_CALLBACK(on_find_next), mw);
    gtk_box_pack_start(GTK_BOX(box), mw->find_next, FALSE, FALSE, 0);

    mw->find_count = gtk_label_new(NULL);
    gtk_label_set_width_chars(GTK_LABEL(mw->find_count), 14);
    gtk_misc_set_alignment(GTK_MISC(mw->find_count), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), mw->find_count, FALSE, FALSE, 4);

    b = gtk_button_new();
    gtk_button_set_relief(GTK_BUTTON(b), GTK_RELIEF_NONE);
    gtk_button_set_focus_on_click(GTK_BUTTON(b), FALSE);
    gtk_container_add(GTK_CONTAINER(b), gtk_image_new_from_stock(GTK_STOCK_CLOSE,
                                                                 GTK_ICON_SIZE_MENU));
    gtk_widget_set_tooltip_text(b, _("Stop finding (Esc)"));
    g_signal_connect(b, "clicked", G_CALLBACK(on_find_close), mw);
    gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
    /* los hijos se ven; la barra, recién con Ctrl+F (no con show_all) */
    gtk_container_foreach(GTK_CONTAINER(box), show_all_cb, NULL);
    gtk_widget_set_no_show_all(box, TRUE);
    return box;
}

static gboolean
search_now(gpointer data)
{
    MainWin    *mw = data;
    const char *q = gtk_entry_get_text(GTK_ENTRY(mw->search));
    mw->search_timer = 0;
    fill_topics(mw, threadview_root(mw->tv));
    /* lo que se busca en los temas también se resalta en el tema abierto,
     * salvo que se esté buscando otra cosa ahí */
    if (*q && (!*gtk_entry_get_text(GTK_ENTRY(mw->find_entry)) ||
               !g_strcmp0(gtk_entry_get_text(GTK_ENTRY(mw->find_entry)), mw->find_synced))) {
        find_set(mw, q);
        g_free(mw->find_synced);
        mw->find_synced = g_strdup(q);
    } else if (!*q && mw->find_synced &&
               !g_strcmp0(gtk_entry_get_text(GTK_ENTRY(mw->find_entry)), mw->find_synced)) {
        on_find_close(NULL, mw);
    }
    return FALSE;
}

static void
on_search_changed(GtkWidget *w, MainWin *mw)
{
    if (mw->search_timer)
        g_source_remove(mw->search_timer);
    mw->search_timer = g_timeout_add(250, search_now, mw);
}

static void
on_search_in(GtkComboBox *c, MainWin *mw)
{
    prefs.search_field = gtk_combo_box_get_active(c);
    if (*gtk_entry_get_text(GTK_ENTRY(mw->search)))
        fill_topics(mw, threadview_root(mw->tv));
}

/* Abre un resultado de la búsqueda general: el grupo, el tema, y lo
 * buscado resaltado en el tema */
static void
open_search_result(const char *sid, const char *group, const char *root, const char *query,
                   gpointer data)
{
    MainWin          *mw = data;
    GtkTreeIter       it;
    GtkTreeSelection *sel;
    GtkTreeModel     *m;

    if (!find_row(mw, sid, group, &it)) {
        set_status(mw, _("That group or feed is no longer in the list"));
        return;
    }
    if (g_strcmp0(sid, mw->cur_server) || g_strcmp0(group, mw->cur_group))
        gtk_tree_selection_select_iter(gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->gview)),
                                       &it);
    /* que el filtro de temas no lo esconda */
    if (*gtk_entry_get_text(GTK_ENTRY(mw->search))) {
        g_signal_handlers_block_by_func(mw->search, on_search_changed, mw);
        gtk_entry_set_text(GTK_ENTRY(mw->search), "");
        g_signal_handlers_unblock_by_func(mw->search, on_search_changed, mw);
    }
    g_free(mw->find_synced);
    mw->find_synced = NULL;
    find_set(mw, query);
    fill_topics(mw, root);
    sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->tview));
    if (gtk_tree_selection_get_selected(sel, &m, &it)) {
        GtkTreePath *p = gtk_tree_model_get_path(m, &it);
        gtk_tree_view_scroll_to_cell(GTK_TREE_VIEW(mw->tview), p, NULL, TRUE, 0.3, 0);
        gtk_tree_path_free(p);
        on_topic_changed(sel, mw);
    } else {
        set_status(mw, _("That topic is no longer in the cache"));
    }
    gtk_window_present(GTK_WINDOW(mw->window));
}

static void
on_global_search(GtkWidget *w, MainWin *mw)
{
    const char *q = gtk_entry_get_text(GTK_ENTRY(mw->find_entry));
    if (!*q)
        q = gtk_entry_get_text(GTK_ENTRY(mw->search));
    searchdlg_show(GTK_WINDOW(mw->window), q, open_search_result, mw);
}

static void
on_find(GtkWidget *w, MainWin *mw)
{
    gtk_widget_grab_focus(mw->search);
}

static void
on_search_icon(GtkEntry *e, GtkEntryIconPosition pos, GdkEvent *ev, MainWin *mw)
{
    if (pos == GTK_ENTRY_ICON_SECONDARY)
        gtk_entry_set_text(e, "");
}

static void
on_about(GtkWidget *w, MainWin *mw)
{
    /* toda la información en el recuadro principal, igual en los cinco
     * programas: sin botones de créditos ni de licencia */
    char *info = g_strdup_printf("%s\n%s", "Copyright © 2026 Santiago Roland Alvarez (@asterismo)",
                                 _("License: GNU GPL version 3 or later"));
    /* el logo grande (el animal con su objeto), no el ícono de la ventana */
    GdkPixbuf *logo = gtk_icon_theme_load_icon(gtk_icon_theme_get_default(), "otternews-logo",
                                               128, 0, NULL);
    gtk_show_about_dialog(GTK_WINDOW(mw->window),
        "program-name", "OtterNews",
        "version", OTTER_VERSION,
        "logo", logo,
        "comments", _("Newsgroup reader (Usenet/NNTP), text only,\nwith topics like in a forum."),
        "copyright", info,
        "website", "https://github.com/asterismo",
        "website-label", "github.com/asterismo",
        NULL);
    if (logo)
        g_object_unref(logo);
    g_free(info);
}

static void
save_geometry(MainWin *mw)
{
    GdkWindow *gw = gtk_widget_get_window(mw->window);
    prefs.maximized = gw && (gdk_window_get_state(gw) & GDK_WINDOW_STATE_MAXIMIZED);
    if (!prefs.maximized)
        gtk_window_get_size(GTK_WINDOW(mw->window), &prefs.win_w, &prefs.win_h);
    prefs.pane_groups = gtk_paned_get_position(GTK_PANED(mw->hpaned));
    prefs.pane_topics = gtk_paned_get_position(GTK_PANED(mw->inner));
}

/* ---------- todo, para otra PC ---------- */

static void
on_export_all(GtkWidget *w, MainWin *mw)
{
    /* que lo que está en memoria quede en los archivos antes de empaquetar */
    save_geometry(mw);
    prefs_save();
    newsrc_save_all();
    feeds_save(NULL);
    offline_save(NULL);
    migrate_export(GTK_WINDOW(mw->window));
}

/* Antes de reemplazar los archivos: parar todo y no guardar nada más */
static void
stop_for_import(gpointer data)
{
    MainWin *mw = data;
    gtk_widget_hide(mw->window);
    while (gtk_events_pending())
        gtk_main_iteration();
    if (mw->refresh_timer)
        g_source_remove(mw->refresh_timer);
    mw->refresh_timer = 0;
    sync_remove_listener(on_sync_event, mw);
    sync_shutdown();
}

static void
on_import_all(GtkWidget *w, MainWin *mw)
{
    migrate_import(GTK_WINDOW(mw->window), stop_for_import, mw);
}

static void
on_quit(GtkWidget *w, MainWin *mw)
{
    save_geometry(mw);
    prefs_save();
    newsrc_save_all();
    gtk_widget_hide(mw->window);
    sync_remove_listener(on_sync_event, mw);
    sync_shutdown();
    gtk_main_quit();
}

static gboolean
on_delete(GtkWidget *w, GdkEvent *ev, MainWin *mw)
{
    on_quit(w, mw);
    return TRUE;
}

/* ---------- menús contextuales ---------- */

static GtkWidget *
popup_item(GtkWidget *menu, const char *stock, const char *label, GCallback cb, MainWin *mw)
{
    GtkWidget *it = gtk_image_menu_item_new_with_mnemonic(label);
    if (stock)
        gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(it),
                                      gtk_image_new_from_stock(stock, GTK_ICON_SIZE_MENU));
    g_signal_connect(it, "activate", cb, mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    return it;
}

/* ---------- canales ---------- */

static void
select_row(MainWin *mw, const char *sid, const char *group)
{
    GtkTreeIter it;
    if (find_row(mw, sid, group, &it))
        gtk_tree_selection_select_iter(gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->gview)),
                                       &it);
}

static void
on_add_feed(GtkWidget *w, MainWin *mw)
{
    FeedConf *f = feeddlg_add(GTK_WINDOW(mw->window));
    if (!f)
        return;
    fill_tree(mw);
    select_row(mw, OTTER_FEEDS_ID, f->id);   /* lo abre y lo baja */
}

static void
on_refresh_feed(GtkWidget *w, MainWin *mw)
{
    FeedConf *f = is_feeds(mw->cur_server) ? feeds_find(mw->cur_group) : NULL;
    if (f)
        sync_feed(f->id, f->url, f->title);
    else
        sync_feeds(mw);
}

static void
on_feed_site(GtkWidget *w, MainWin *mw)
{
    FeedConf *f = feeds_find(mw->cur_group);
    if (f)
        open_link(mw, f->site ? f->site : f->url);
}

static void
on_rename_feed(GtkWidget *w, MainWin *mw)
{
    FeedConf *f = feeds_find(mw->cur_group);
    if (f && feeddlg_rename(GTK_WINDOW(mw->window), f)) {
        refresh_group_counts(mw, OTTER_FEEDS_ID, f->id);
        fill_topics(mw, threadview_root(mw->tv));
        if (f->title_auto)
            sync_feed(f->id, f->url, f->title);
    }
}

static void
on_remove_feed(GtkWidget *w, MainWin *mw)
{
    FeedConf *f = feeds_find(mw->cur_group);
    if (!f || !feeddlg_confirm_remove(GTK_WINDOW(mw->window), f))
        return;
    feeds_remove(f->id);
    feeds_save(NULL);
    newsrc_save_all();
    g_free(mw->cur_group);
    mw->cur_group = NULL;
    free_topics(mw);
    fill_topics(mw, NULL);
    threadview_clear(mw->tv, NULL);
    fill_tree(mw);
    select_row(mw, OTTER_FEEDS_ID, NULL);
    update_actions(mw);
}

static void
on_import_opml(GtkWidget *w, MainWin *mw)
{
    if (feeddlg_import_opml(GTK_WINDOW(mw->window)) > 0) {
        fill_tree(mw);
        sync_feeds(mw);
    }
}

static void
on_export_opml(GtkWidget *w, MainWin *mw)
{
    feeddlg_export_opml(GTK_WINDOW(mw->window));
}

static void
on_open_entry(GtkWidget *w, MainWin *mw)
{
    char  *root = selected_root(mw);
    Topic *t = topic_by_root(mw, root);
    if (t) {
        GBytes *b = store_load_article(mw->cur_server, t->root_id);
        if (b) {
            Article *a = article_parse(g_bytes_get_data(b, NULL), g_bytes_get_size(b));
            open_link(mw, article_header(a, "X-Link"));
            article_free(a);
            g_bytes_unref(b);
        }
    }
    g_free(root);
}

static void
on_keep_downloaded(GtkCheckMenuItem *it, MainWin *mw)
{
    gboolean on = gtk_check_menu_item_get_active(it);
    if (!mw->cur_group || is_feeds(mw->cur_server))
        return;
    offline_set(mw->cur_server, mw->cur_group, on);
    offline_save(NULL);
    if (on) {
        set_status(mw, _("%s: downloading all the messages, in the background…"), mw->cur_group);
        sync_bodies(mw->cur_server, mw->cur_group);
    } else {
        sync_cancel_bodies(mw->cur_server, mw->cur_group);
        set_status(mw, _("%s: only the messages you open will be downloaded"), mw->cur_group);
    }
}

static void
on_download_all(GtkWidget *w, MainWin *mw)
{
    if (!mw->cur_group || is_feeds(mw->cur_server))
        return;
    set_status(mw, _("%s: downloading all the messages, in the background…"), mw->cur_group);
    sync_bodies(mw->cur_server, mw->cur_group);
}

static void
on_unsubscribe(GtkWidget *w, MainWin *mw)
{
    if (!mw->cur_group)
        return;
    if (offline_get(mw->cur_server, mw->cur_group)) {
        sync_cancel_bodies(mw->cur_server, mw->cur_group);
        offline_set(mw->cur_server, mw->cur_group, FALSE);
        offline_save(NULL);
    }
    newsrc_set_subscribed(newsrc_get(mw->cur_server), mw->cur_group, FALSE);
    g_free(mw->cur_group);
    mw->cur_group = NULL;
    free_topics(mw);
    fill_topics(mw, NULL);
    threadview_clear(mw->tv, NULL);
    fill_tree(mw);
    update_actions(mw);
}

static void
on_edit_server(GtkWidget *w, MainWin *mw)
{
    Server *s = cur_server(mw);
    if (s && serverdlg_edit(GTK_WINDOW(mw->window), s))
        on_servers_changed(NULL, mw);
}

static gboolean
on_gview_button(GtkWidget *w, GdkEventButton *ev, MainWin *mw)
{
    GtkTreePath *path;
    GtkWidget   *menu;

    if (ev->type != GDK_BUTTON_PRESS || ev->button != 3)
        return FALSE;
    if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int) ev->x, (int) ev->y, &path,
                                       NULL, NULL, NULL))
        return FALSE;
    gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(w)), path);
    gtk_tree_path_free(path);
    menu = gtk_menu_new();
    if (is_feeds(mw->cur_server)) {
        if (mw->cur_group) {
            popup_item(menu, GTK_STOCK_REFRESH, _("_Refresh"), G_CALLBACK(on_refresh_feed), mw);
            popup_item(menu, OTTER_STOCK_MARK_READ, _("_Mark All as Read"),
                       G_CALLBACK(on_mark_group_read), mw);
            popup_item(menu, GTK_STOCK_HOME, _("Open the _Site"), G_CALLBACK(on_feed_site), mw);
            popup_item(menu, GTK_STOCK_EDIT, _("Re_name…"),
                       G_CALLBACK(on_rename_feed), mw);
            gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
            popup_item(menu, GTK_STOCK_REMOVE, _("_Remove the Feed"), G_CALLBACK(on_remove_feed), mw);
        } else {
            popup_item(menu, GTK_STOCK_ADD, _("_Add Feed…"), G_CALLBACK(on_add_feed), mw);
            popup_item(menu, GTK_STOCK_REFRESH, _("Refresh _All"),
                       G_CALLBACK(on_refresh_feed), mw);
            gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
            popup_item(menu, GTK_STOCK_OPEN, _("_Import OPML…"), G_CALLBACK(on_import_opml), mw);
            popup_item(menu, GTK_STOCK_SAVE_AS, _("_Export OPML…"),
                       G_CALLBACK(on_export_opml), mw);
        }
        gtk_widget_show_all(menu);
        gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev->button, ev->time);
        return TRUE;
    }
    popup_item(menu, GTK_STOCK_REFRESH, _("_Refresh"), G_CALLBACK(on_refresh), mw);
    if (mw->cur_group) {
        popup_item(menu, OTTER_STOCK_NEW_TOPIC, _("_New Topic…"), G_CALLBACK(on_new_topic), mw);
        popup_item(menu, OTTER_STOCK_MARK_READ, _("_Mark All as Read"),
                   G_CALLBACK(on_mark_group_read), mw);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
        {
            /* para leer sin conexión y para que la búsqueda en el texto lo cubra todo */
            GtkWidget *ck = gtk_check_menu_item_new_with_mnemonic(
                _("_Keep the Whole Group Downloaded"));
            gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(ck),
                                           offline_get(mw->cur_server, mw->cur_group));
            gtk_widget_set_tooltip_text(ck, _("Download every message, not only the ones you "
                                              "open, and keep doing it with the new ones: to "
                                              "read offline and to search the whole text."));
            g_signal_connect(ck, "toggled", G_CALLBACK(on_keep_downloaded), mw);
            gtk_menu_shell_append(GTK_MENU_SHELL(menu), ck);
            if (!offline_get(mw->cur_server, mw->cur_group))
                popup_item(menu, GTK_STOCK_SAVE, _("_Download All Messages Now"),
                           G_CALLBACK(on_download_all), mw);
        }
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
        popup_item(menu, GTK_STOCK_REMOVE, _("_Unsubscribe"), G_CALLBACK(on_unsubscribe), mw);
    } else {
        popup_item(menu, OTTER_STOCK_GROUPS, _("_Groups…"), G_CALLBACK(on_groups), mw);
        popup_item(menu, GTK_STOCK_PROPERTIES, _("_Edit Server…"),
                   G_CALLBACK(on_edit_server), mw);
    }
    gtk_widget_show_all(menu);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev->button, ev->time);
    return TRUE;
}

static gboolean
on_tview_button(GtkWidget *w, GdkEventButton *ev, MainWin *mw)
{
    GtkTreePath *path;
    GtkWidget   *menu, *it;

    if (ev->type != GDK_BUTTON_PRESS || ev->button != 3)
        return FALSE;
    if (!gtk_tree_view_get_path_at_pos(GTK_TREE_VIEW(w), (int) ev->x, (int) ev->y, &path,
                                       NULL, NULL, NULL))
        return FALSE;
    gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(w)), path);
    gtk_tree_path_free(path);
    menu = gtk_menu_new();
    if (is_feeds(mw->cur_server))
        popup_item(menu, GTK_STOCK_JUMP_TO, _("_Open in the Browser"), G_CALLBACK(on_open_entry), mw);
    else
        popup_item(menu, OTTER_STOCK_REPLY, _("_Reply…"), G_CALLBACK(on_reply), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), gtk_separator_menu_item_new());
    it = popup_item(menu, OTTER_STOCK_MARK_READ, _("Mark as _Read"), G_CALLBACK(on_mark_topic), mw);
    g_object_set_data(G_OBJECT(it), "leido", GINT_TO_POINTER(1));
    it = popup_item(menu, NULL, _("Mark as _Unread"), G_CALLBACK(on_mark_topic), mw);
    g_object_set_data(G_OBJECT(it), "leido", GINT_TO_POINTER(0));
    gtk_widget_show_all(menu);
    gtk_menu_popup(GTK_MENU(menu), NULL, NULL, NULL, NULL, ev->button, ev->time);
    return TRUE;
}

/* ====================================================================
 * Construcción
 * ==================================================================== */

static GtkWidget *
add_item(GtkWidget *menu, const char *stock, const char *label, GtkAccelGroup *accel,
         guint key, GdkModifierType mods, GCallback cb, MainWin *mw)
{
    GtkWidget *item = gtk_image_menu_item_new_with_mnemonic(label);
    if (stock)
        gtk_image_menu_item_set_image(GTK_IMAGE_MENU_ITEM(item),
                                      gtk_image_new_from_stock(stock, GTK_ICON_SIZE_MENU));
    if (key)
        gtk_widget_add_accelerator(item, "activate", accel, key, mods, GTK_ACCEL_VISIBLE);
    if (cb)
        g_signal_connect(item, "activate", cb, mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), item);
    return item;
}

static void
add_top(GtkWidget *bar, const char *label, GtkWidget *menu)
{
    GtkWidget *top = gtk_menu_item_new_with_mnemonic(label);
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(top), menu);
    gtk_menu_shell_append(GTK_MENU_SHELL(bar), top);
}

static GtkWidget *
check_item(GtkWidget *menu, const char *label, GtkAccelGroup *accel, guint key,
           GdkModifierType mods)
{
    GtkWidget *it = gtk_check_menu_item_new_with_mnemonic(label);
    if (key)
        gtk_widget_add_accelerator(it, "activate", accel, key, mods, GTK_ACCEL_VISIBLE);
    gtk_menu_shell_append(GTK_MENU_SHELL(menu), it);
    return it;
}

static GtkWidget *
build_menubar(MainWin *mw, GtkAccelGroup *accel)
{
    GtkWidget *bar = gtk_menu_bar_new(), *m, *it;
    GSList    *grp = NULL;
    int        i;

    m = gtk_menu_new();
    add_item(m, GTK_STOCK_REFRESH, _("_Check for New Messages"), accel, GDK_KEY_F5, 0,
             G_CALLBACK(on_refresh), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    mw->mi_new = add_item(m, OTTER_STOCK_NEW_TOPIC, _("_New Topic…"), accel, GDK_KEY_n,
                          GDK_CONTROL_MASK, G_CALLBACK(on_new_topic), mw);
    mw->mi_reply = add_item(m, OTTER_STOCK_REPLY, _("_Reply…"), accel, GDK_KEY_r,
                            GDK_CONTROL_MASK, G_CALLBACK(on_reply), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    add_item(m, GTK_STOCK_SAVE_AS, _("_Export Settings…"), accel, 0, 0,
             G_CALLBACK(on_export), mw);
    add_item(m, GTK_STOCK_OPEN, _("_Import Settings…"), accel, 0, 0,
             G_CALLBACK(on_import), mw);
    add_item(m, NULL, _("Export E_verything (for Another PC)…"), accel, GDK_KEY_e,
             GDK_CONTROL_MASK | GDK_SHIFT_MASK, G_CALLBACK(on_export_all), mw);
    add_item(m, NULL, _("Import Every_thing…"), accel, GDK_KEY_i,
             GDK_CONTROL_MASK | GDK_SHIFT_MASK, G_CALLBACK(on_import_all), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    add_item(m, NULL, _("Import _Feeds (OPML)…"), accel, 0, 0, G_CALLBACK(on_import_opml), mw);
    add_item(m, NULL, _("Export F_eeds (OPML)…"), accel, 0, 0, G_CALLBACK(on_export_opml), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    add_item(m, GTK_STOCK_QUIT, _("_Quit"), accel, GDK_KEY_q, GDK_CONTROL_MASK,
             G_CALLBACK(on_quit), mw);
    add_top(bar, _("_File"), m);

    m = gtk_menu_new();
    add_item(m, GTK_STOCK_FIND, _("_Find in Topic"), accel, GDK_KEY_f, GDK_CONTROL_MASK,
             G_CALLBACK(on_find_in_topic), mw);
    add_item(m, NULL, _("Find _Next"), accel, GDK_KEY_F3, 0, G_CALLBACK(on_find_next), mw);
    add_item(m, NULL, _("Find _Previous"), accel, GDK_KEY_F3, GDK_SHIFT_MASK,
             G_CALLBACK(on_find_prev), mw);
    add_item(m, NULL, _("Filter _Topics"), accel, GDK_KEY_k, GDK_CONTROL_MASK,
             G_CALLBACK(on_find), mw);
    add_item(m, GTK_STOCK_FIND, _("Find in _All Groups and Feeds…"), accel, GDK_KEY_f,
             GDK_CONTROL_MASK | GDK_SHIFT_MASK, G_CALLBACK(on_global_search), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    add_item(m, GTK_STOCK_MEDIA_NEXT, _("_Next Topic with New Messages"), accel, GDK_KEY_space,
             GDK_CONTROL_MASK, G_CALLBACK(on_next_unread), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    it = add_item(m, OTTER_STOCK_MARK_READ, _("Mark the Topic as _Read"), accel, 0, 0,
                  G_CALLBACK(on_mark_topic), mw);
    g_object_set_data(G_OBJECT(it), "leido", GINT_TO_POINTER(1));
    it = add_item(m, NULL, _("Mark the Topic as _Unread"), accel, GDK_KEY_u,
                  GDK_CONTROL_MASK, G_CALLBACK(on_mark_topic), mw);
    g_object_set_data(G_OBJECT(it), "leido", GINT_TO_POINTER(0));
    add_item(m, NULL, _("Mark the _Whole Group as Read"), accel, GDK_KEY_m,
             GDK_CONTROL_MASK | GDK_SHIFT_MASK, G_CALLBACK(on_mark_group_read), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    add_item(m, OTTER_STOCK_GROUPS, _("_Groups…"), accel, GDK_KEY_g, GDK_CONTROL_MASK,
             G_CALLBACK(on_groups), mw);
    add_item(m, OTTER_STOCK_SERVER, _("S_ervers…"), accel, 0, 0, G_CALLBACK(on_servers), mw);
    add_item(m, GTK_STOCK_ADD, _("_Add Server…"), accel, 0, 0, G_CALLBACK(on_add_server), mw);
    add_item(m, OTTER_STOCK_FEED, _("Add RSS _Feed…"), accel, GDK_KEY_l, GDK_CONTROL_MASK,
             G_CALLBACK(on_add_feed), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    add_item(m, GTK_STOCK_PREFERENCES, _("_Preferences…"), accel, GDK_KEY_p, GDK_CONTROL_MASK,
             G_CALLBACK(on_prefs), mw);
    add_top(bar, _("_Edit"), m);

    m = gtk_menu_new();
    {
        const char *names[2] = { _("Topic as _Conversation (by Date)"),
                                 _("Topic as Reply _Tree") };
        for (i = 0; i < 2; i++) {
            mw->mi_view[i] = gtk_radio_menu_item_new_with_mnemonic(grp, names[i]);
            grp = gtk_radio_menu_item_get_group(GTK_RADIO_MENU_ITEM(mw->mi_view[i]));
            g_object_set_data(G_OBJECT(mw->mi_view[i]), "modo", GINT_TO_POINTER(i));
            gtk_menu_shell_append(GTK_MENU_SHELL(m), mw->mi_view[i]);
        }
    }
    add_item(m, NULL, _("Change Topic _View"), accel, GDK_KEY_t, GDK_CONTROL_MASK,
             G_CALLBACK(on_toggle_view), mw);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    mw->mi_unread_only = check_item(m, _("Only Topics with _New Messages"), accel, GDK_KEY_h,
                                    GDK_CONTROL_MASK);
    mw->mi_expand = check_item(m, _("Unfold All _Quotes"), accel, 0, 0);
    mw->mi_mono = check_item(m, _("_Fixed-Width Text"), accel, 0, 0);
    gtk_menu_shell_append(GTK_MENU_SHELL(m), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(m), tbstyle_menu_item(accel));   /* Ctrl+Alt+H */
    add_top(bar, _("_View"), m);

    m = gtk_menu_new();
    add_item(m, GTK_STOCK_ABOUT, _("_About OtterNews"), accel, 0, 0, G_CALLBACK(on_about), mw);
    add_top(bar, _("_Help"), m);
    return bar;
}

static GtkWidget *
tool_button(GtkWidget *tb, const char *stock, const char *label, const char *tip,
            GCallback cb, MainWin *mw)
{
    GtkToolItem *it = gtk_tool_button_new_from_stock(stock);
    gtk_tool_button_set_label(GTK_TOOL_BUTTON(it), label);
    gtk_widget_set_tooltip_text(GTK_WIDGET(it), tip);
    g_signal_connect(it, "clicked", cb, mw);
    gtk_toolbar_insert(GTK_TOOLBAR(tb), it, -1);
    return GTK_WIDGET(it);
}

static GtkWidget *
build_toolbar(MainWin *mw)
{
    GtkWidget *tb = gtk_toolbar_new();

    tool_button(tb, GTK_STOCK_REFRESH, _("Refresh"),
                _("Check for new messages in the subscribed groups (F5)"),
                G_CALLBACK(on_refresh), mw);
    gtk_toolbar_insert(GTK_TOOLBAR(tb), gtk_separator_tool_item_new(), -1);
    mw->tb_new = tool_button(tb, OTTER_STOCK_NEW_TOPIC, _("New Topic"),
                             _("Start a new topic in the group (Ctrl+N)"),
                             G_CALLBACK(on_new_topic), mw);
    mw->tb_reply = tool_button(tb, OTTER_STOCK_REPLY, _("Reply"),
                               _("Reply to the selected message, or to the "
                                 "last one of the topic (Ctrl+R)"),
                               G_CALLBACK(on_reply), mw);
    mw->tb_read = tool_button(tb, OTTER_STOCK_MARK_READ, _("All Read"),
                              _("Mark the whole group as read (Ctrl+Shift+M)"),
                              G_CALLBACK(on_mark_group_read), mw);
    tool_button(tb, GTK_STOCK_FIND, _("Search"),
                _("Find in all groups and feeds (Ctrl+Shift+F)"),
                G_CALLBACK(on_global_search), mw);
    gtk_toolbar_insert(GTK_TOOLBAR(tb), gtk_separator_tool_item_new(), -1);
    tool_button(tb, OTTER_STOCK_GROUPS, _("Groups"),
                _("See the server's list of groups and subscribe (Ctrl+G)"),
                G_CALLBACK(on_groups), mw);
    tool_button(tb, OTTER_STOCK_SERVER, _("Servers"),
                _("Add, edit or remove news servers"), G_CALLBACK(on_servers), mw);
    tool_button(tb, OTTER_STOCK_FEED, _("RSS Feed"),
                _("Add an RSS or Atom feed (Ctrl+L)"), G_CALLBACK(on_add_feed), mw);
    tbstyle_add(tb);   /* normal o compacta (Ver → Barra de herramientas compacta) */
    return tb;
}

static GtkWidget *
scrolled(GtkWidget *child)
{
    GtkWidget *sw = gtk_scrolled_window_new(NULL, NULL);
    /* sin barra horizontal: las columnas largas se cortan con «…» */
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), child);
    return sw;
}

static GtkWidget *
build_group_view(MainWin *mw)
{
    GtkTreeViewColumn *col;
    GtkCellRenderer   *r;

    mw->gstore = gtk_tree_store_new(G_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                    G_TYPE_STRING, G_TYPE_INT);
    mw->gview = gtk_tree_view_new_with_model(GTK_TREE_MODEL(mw->gstore));
    col = gtk_tree_view_column_new();
    gtk_tree_view_column_set_title(col, _("Servers and groups"));
    r = gtk_cell_renderer_pixbuf_new();
    gtk_tree_view_column_pack_start(col, r, FALSE);
    gtk_tree_view_column_add_attribute(col, r, "stock-id", G_ICON);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    gtk_tree_view_column_pack_start(col, r, TRUE);
    gtk_tree_view_column_add_attribute(col, r, "markup", G_MARKUP);
    gtk_tree_view_append_column(GTK_TREE_VIEW(mw->gview), col);
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(mw->gview), G_MARKUP);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->gview)), "changed",
                     G_CALLBACK(on_group_changed), mw);
    g_signal_connect(mw->gview, "button-press-event", G_CALLBACK(on_gview_button), mw);
    return scrolled(mw->gview);
}

static GtkWidget *
build_topic_view(MainWin *mw)
{
    GtkWidget         *box, *bar, *ico;
    GtkTreeViewColumn *c;
    GtkCellRenderer   *r;

    mw->tstore = gtk_list_store_new(T_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                    G_TYPE_INT64, G_TYPE_INT, G_TYPE_STRING, G_TYPE_STRING);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(mw->tstore), T_LAST_SORT,
                                         GTK_SORT_DESCENDING);
    mw->tview = gtk_tree_view_new_with_model(GTK_TREE_MODEL(mw->tstore));
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(mw->tview), TRUE);
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(mw->tview), T_TOOLTIP);

    r = gtk_cell_renderer_text_new();
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, "ypad", 3, NULL);
    c = gtk_tree_view_column_new_with_attributes(_("Topic (by latest activity)"), r,
                                                 "markup", T_MARKUP, NULL);
    gtk_tree_view_column_set_expand(c, TRUE);
    gtk_tree_view_column_set_sort_column_id(c, T_LAST_SORT);
    gtk_tree_view_append_column(GTK_TREE_VIEW(mw->tview), c);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "foreground", "#D9480F", "weight", PANGO_WEIGHT_BOLD, "xalign", 0.5, NULL);
    c = gtk_tree_view_column_new_with_attributes(_("New"), r, "text", T_NEW, NULL);
    gtk_tree_view_column_set_sort_column_id(c, T_UNREAD);
    gtk_tree_view_append_column(GTK_TREE_VIEW(mw->tview), c);

    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->tview)), "changed",
                     G_CALLBACK(on_topic_changed), mw);
    g_signal_connect(mw->tview, "button-press-event", G_CALLBACK(on_tview_button), mw);

    box = gtk_vbox_new(FALSE, 4);
    mw->topics_title = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(mw->topics_title), _("<b>Topics</b>"));
    gtk_misc_set_alignment(GTK_MISC(mw->topics_title), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(mw->topics_title), PANGO_ELLIPSIZE_END);
    gtk_misc_set_padding(GTK_MISC(mw->topics_title), 4, 2);
    gtk_box_pack_start(GTK_BOX(box), mw->topics_title, FALSE, FALSE, 0);

    bar = gtk_hbox_new(FALSE, 4);
    ico = gtk_image_new_from_stock(GTK_STOCK_FIND, GTK_ICON_SIZE_MENU);
    gtk_box_pack_start(GTK_BOX(bar), ico, FALSE, FALSE, 2);
    mw->search = gtk_entry_new();
    gtk_entry_set_icon_from_stock(GTK_ENTRY(mw->search), GTK_ENTRY_ICON_SECONDARY,
                                  GTK_STOCK_CLEAR);
    gtk_entry_set_icon_tooltip_text(GTK_ENTRY(mw->search), GTK_ENTRY_ICON_SECONDARY,
                                    _("Clear the search"));
    gtk_widget_set_tooltip_text(mw->search, _("Filter topics (Ctrl+K). Case "
                                              "and accents do not matter. "
                                              "“Text” searches the "
                                              "messages already downloaded."));
    g_signal_connect(mw->search, "changed", G_CALLBACK(on_search_changed), mw);
    g_signal_connect(mw->search, "icon-press", G_CALLBACK(on_search_icon), mw);
    gtk_box_pack_start(GTK_BOX(bar), mw->search, TRUE, TRUE, 0);
    mw->search_in = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(mw->search_in), _("in the subject"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(mw->search_in), _("by author"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(mw->search_in), _("in the text"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(mw->search_in), prefs.search_field);
    g_signal_connect(mw->search_in, "changed", G_CALLBACK(on_search_in), mw);
    gtk_box_pack_start(GTK_BOX(bar), mw->search_in, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 0);

    gtk_box_pack_start(GTK_BOX(box), scrolled(mw->tview), TRUE, TRUE, 0);
    return box;
}

MainWin *
mainwin_new(void)
{
    MainWin       *mw = g_new0(MainWin, 1);
    GtkAccelGroup *accel = gtk_accel_group_new();
    GtkWidget     *vbox;

    mw->session_pw = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    mw->asking = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    mw->text_cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    mw->own_posts = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    sync_add_listener(on_sync_event, mw);

    mw->window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(mw->window), "OtterNews");
    gtk_window_set_default_size(GTK_WINDOW(mw->window), prefs.win_w, prefs.win_h);
    if (prefs.maximized)
        gtk_window_maximize(GTK_WINDOW(mw->window));
    gtk_window_add_accel_group(GTK_WINDOW(mw->window), accel);
    g_signal_connect(mw->window, "delete-event", G_CALLBACK(on_delete), mw);

    vbox = gtk_vbox_new(FALSE, 0);
    gtk_container_add(GTK_CONTAINER(mw->window), vbox);
    gtk_box_pack_start(GTK_BOX(vbox), build_menubar(mw, accel), FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), build_toolbar(mw), FALSE, FALSE, 0);

    mw->hpaned = gtk_hpaned_new();
    gtk_container_set_border_width(GTK_CONTAINER(mw->hpaned), 3);
    gtk_box_pack_start(GTK_BOX(vbox), mw->hpaned, TRUE, TRUE, 0);
    gtk_paned_pack1(GTK_PANED(mw->hpaned), build_group_view(mw), FALSE, FALSE);
    mw->inner = gtk_hpaned_new();
    gtk_paned_pack2(GTK_PANED(mw->hpaned), mw->inner, TRUE, FALSE);
    gtk_paned_pack1(GTK_PANED(mw->inner), build_topic_view(mw), FALSE, FALSE);
    mw->tv = threadview_new();
    threadview_set_reply_func(mw->tv, on_reply_link, mw);
    gtk_paned_pack2(GTK_PANED(mw->inner), threadview_widget(mw->tv), TRUE, FALSE);
    gtk_paned_set_position(GTK_PANED(mw->hpaned), prefs.pane_groups);
    gtk_paned_set_position(GTK_PANED(mw->inner), prefs.pane_topics);

    mw->status = gtk_statusbar_new();
    /* la barra de búsqueda va en la barra de estado, a la derecha */
    mw->findbar = build_findbar(mw);
    gtk_box_pack_start(GTK_BOX(mw->status), mw->findbar, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), mw->status, FALSE, FALSE, 0);
    threadview_set_find_func(mw->tv, on_find_result, mw);

    mw->syncing_menu = TRUE;
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mw->mi_view[prefs.view]), TRUE);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mw->mi_unread_only), prefs.unread_only);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mw->mi_expand), prefs.expand_quotes);
    gtk_check_menu_item_set_active(GTK_CHECK_MENU_ITEM(mw->mi_mono), prefs.monospace);
    mw->syncing_menu = FALSE;
    g_signal_connect(mw->mi_view[0], "toggled", G_CALLBACK(on_view_mode), mw);
    g_signal_connect(mw->mi_view[1], "toggled", G_CALLBACK(on_view_mode), mw);
    g_signal_connect(mw->mi_unread_only, "toggled", G_CALLBACK(on_unread_only), mw);
    g_signal_connect(mw->mi_expand, "toggled", G_CALLBACK(on_expand_quotes), mw);
    g_signal_connect(mw->mi_mono, "toggled", G_CALLBACK(on_monospace), mw);

    gtk_widget_show_all(mw->window);
    fill_tree(mw);
    update_actions(mw);
    threadview_clear(mw->tv, _("Welcome to OtterNews.\n\nChoose a group on the left."));
    set_status(mw, _("Ready."));
    return mw;
}

static gboolean
first_run(gpointer data)
{
    MainWin            *mw = data;
    GtkWidget          *d;
    guint               n;
    const ServerPreset *club = server_presets(&n);
    int                 r;

    d = gtk_message_dialog_new(GTK_WINDOW(mw->window), GTK_DIALOG_MODAL,
                               GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                               _("There is no news server yet"));
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        _("To start reading right away, without an account, there is the "
          "tilde.club server (news.tilde.club, with SSL/TLS), which shares "
          "the tilde.* groups with the rest of the tildeverse.\n\nYou can "
          "also choose another known server (tilde.green, Eternal "
          "September) or enter the details of any other.\n\nTo read only "
          "RSS or Atom feeds, choose “Later” and use the “RSS Feed” button."));
    gtk_dialog_add_buttons(GTK_DIALOG(d), _("_Later"), GTK_RESPONSE_CANCEL,
                           _("_Other Server…"), GTK_RESPONSE_REJECT,
                           _("_Read tilde.club"), GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    if (r == GTK_RESPONSE_ACCEPT) {
        Server *s = server_new();
        server_apply_preset(s, &club[0]);
        servers_add(s);
        servers_save(NULL);
        start_server(mw, s);
        fill_tree(mw);
        groupsdlg_open(GTK_WINDOW(mw->window), s, on_groups_changed, mw);
    } else if (r == GTK_RESPONSE_REJECT) {
        on_add_server(NULL, mw);
    }
    return FALSE;
}

void
mainwin_start(MainWin *mw)
{
    GPtrArray *a = servers_get();
    guint      i;

    restart_refresh_timer(mw);
    store_cleanup_async(prefs.cache_days);
    sync_feeds(mw);
    if (!a->len && !feeds_get()->len) {
        g_idle_add(first_run, mw);
        return;
    }
    for (i = 0; i < a->len; i++) {
        start_server(mw, a->pdata[i]);
        sync_subscribed(mw, a->pdata[i]);
    }
    /* volver al último grupo abierto */
    if (prefs.last_server && (servers_find(prefs.last_server) || is_feeds(prefs.last_server))) {
        GtkTreeIter it;
        if (find_row(mw, prefs.last_server, prefs.last_group, &it) ||
            find_row(mw, prefs.last_server, NULL, &it))
            gtk_tree_selection_select_iter(
                gtk_tree_view_get_selection(GTK_TREE_VIEW(mw->gview)), &it);
    }
}
