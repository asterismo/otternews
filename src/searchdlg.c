/* searchdlg.c - buscar en todos los grupos y canales
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <gdk/gdkkeysyms.h>
#include "searchdlg.h"
#include "feeds.h"
#include "mime.h"
#include "newsrc.h"
#include "server.h"
#include "store.h"
#include "threader.h"
#include "threadview.h"
#include "otternews.h"
#include "prefs.h"
#include "i18n.h"

#define MAX_RESULTS 2000

enum { R_SUBJECT, R_WHERE, R_AUTHOR, R_DATE, R_DATE_SORT, R_HITS,
       R_SERVER, R_GROUP, R_ROOT, R_N };

enum { SCOPE_ALL, SCOPE_NEWS, SCOPE_FEEDS };

typedef struct {
    char *server, *group, *label;
} Target;

typedef struct {
    GtkWidget      *win, *entry, *field, *scope, *go, *stop, *view, *info;
    GtkListStore   *store;
    SearchOpenFunc  func;
    gpointer        data;
    char           *query;      /* lo buscado, tal cual se escribió */
    guint           results;
    gboolean        running;
} SearchDlg;

static SearchDlg *dlg;
/* cambia en cada búsqueda y al cerrar: el hilo viejo ve que no es la suya y para */
static gint       generation;

/* Una búsqueda en curso (vive en el hilo) */
typedef struct {
    gint         generation;
    char        *q;             /* ya sin tildes ni mayúsculas */
    SearchField  field;
    GPtrArray   *targets;       /* Target* */
} Job;

/* Lo que el hilo manda a la ventana */
typedef struct {
    gint     generation;
    gboolean done;
    guint    searched;          /* grupos revisados */
    char    *subject, *where, *author, *server, *group, *root;
    gint64   date;
    int      hits;
} Msg;

static void
target_free(Target *t)
{
    g_free(t->server);
    g_free(t->group);
    g_free(t->label);
    g_free(t);
}

static void
msg_free(Msg *m)
{
    g_free(m->subject); g_free(m->where); g_free(m->author);
    g_free(m->server); g_free(m->group); g_free(m->root);
    g_free(m);
}

/* ====================================================================
 * El hilo
 * ==================================================================== */

static gboolean
cancelled(const Job *j)
{
    return g_atomic_int_get(&generation) != j->generation;
}

static gboolean
deliver(gpointer data)
{
    Msg *m = data;
    if (dlg && m->generation == g_atomic_int_get(&generation)) {
        if (m->done) {
            char *t;
            dlg->running = FALSE;
            gtk_widget_set_sensitive(dlg->stop, FALSE);
            gtk_widget_set_sensitive(dlg->go, TRUE);
            if (!dlg->results)
                t = g_strdup(_("No topics found."));
            else if (dlg->results >= MAX_RESULTS)
                t = g_strdup_printf(_("The first %u topics found; narrow the search to see "
                                      "the rest."), dlg->results);
            else
                t = g_strdup_printf(ngettext("%u topic found.", "%u topics found.",
                                             dlg->results), dlg->results);
            gtk_label_set_text(GTK_LABEL(dlg->info), t);
            g_free(t);
        } else if (m->root) {
            GtkTreeIter it;
            char       *d = otter_short_date(m->date);
            gtk_list_store_insert_with_values(dlg->store, &it, -1,
                R_SUBJECT, m->subject, R_WHERE, m->where, R_AUTHOR, m->author,
                R_DATE, d, R_DATE_SORT, m->date, R_HITS, m->hits, R_SERVER, m->server,
                R_GROUP, m->group, R_ROOT, m->root, -1);
            g_free(d);
            dlg->results++;
        } else {
            char *t = g_strdup_printf(_("Searching… (%u groups and feeds looked at, %u "
                                        "topics found)"), m->searched, dlg->results);
            gtk_label_set_text(GTK_LABEL(dlg->info), t);
            g_free(t);
        }
    }
    msg_free(m);
    return FALSE;
}

static int
count_hits(const Job *j, const char *sid, const Topic *t)
{
    guint i;
    int   n = 0;
    for (i = 0; i < t->tree->len; i++) {
        Overview *o = ((TPost *) t->tree->pdata[i])->ov;
        char     *h = NULL;
        if (j->field == SEARCH_SUBJECT)
            h = otter_fold(o->subject);
        else if (j->field == SEARCH_AUTHOR)
            h = otter_fold(o->from);
        else {
            /* solo lo que está bajado: no se le pide nada al servidor */
            GBytes *b = store_load_article(sid, o->msgid);
            if (b) {
                Article *a = article_parse(g_bytes_get_data(b, NULL), g_bytes_get_size(b));
                char    *both = g_strconcat(o->subject, "\n", a->body, NULL);
                h = otter_fold(both);
                g_free(both);
                article_free(a);
                g_bytes_unref(b);
            } else {
                h = otter_fold(o->subject);   /* sin bajar: al menos el asunto */
            }
        }
        if (h && strstr(h, j->q))
            n++;
        g_free(h);
    }
    return n;
}

static gpointer
search_thread(gpointer data)
{
    Job   *j = data;
    guint  i, k, found = 0;
    Msg   *m;

    for (i = 0; i < j->targets->len && !cancelled(j) && found < MAX_RESULTS; i++) {
        Target    *tg = j->targets->pdata[i];
        GPtrArray *ovs = store_load_over(tg->server, tg->group);
        GPtrArray *topics;

        m = g_new0(Msg, 1);
        m->generation = j->generation;
        m->searched = i + 1;
        g_idle_add(deliver, m);
        if (!ovs)
            continue;
        topics = threader_build(ovs);
        for (k = 0; k < topics->len && !cancelled(j) && found < MAX_RESULTS; k++) {
            Topic *t = topics->pdata[k];
            int    n = count_hits(j, tg->server, t);
            if (!n)
                continue;
            m = g_new0(Msg, 1);
            m->generation = j->generation;
            m->subject = g_strdup(t->subject);
            m->where = g_strdup(tg->label);
            m->author = g_strdup(t->starter->author);
            m->date = t->last;
            m->hits = n;
            m->server = g_strdup(tg->server);
            m->group = g_strdup(tg->group);
            m->root = g_strdup(t->root_id);
            g_idle_add(deliver, m);
            found++;
        }
        g_ptr_array_free(topics, TRUE);
        g_ptr_array_free(ovs, TRUE);
    }
    m = g_new0(Msg, 1);
    m->generation = j->generation;
    m->done = TRUE;
    g_idle_add(deliver, m);

    g_ptr_array_free(j->targets, TRUE);
    g_free(j->q);
    g_free(j);
    return NULL;
}

/* ====================================================================
 * La ventana
 * ==================================================================== */

static GPtrArray *
collect_targets(int scope)
{
    GPtrArray *a = g_ptr_array_new_with_free_func((GDestroyNotify) target_free);
    guint      i, k;

    if (scope != SCOPE_FEEDS) {
        GPtrArray *srv = servers_get();
        for (i = 0; i < srv->len; i++) {
            Server    *s = srv->pdata[i];
            GPtrArray *subs = newsrc_subscribed(newsrc_get(s->id));
            for (k = 0; k < subs->len; k++) {
                Target *t = g_new0(Target, 1);
                t->server = g_strdup(s->id);
                t->group = g_strdup(subs->pdata[k]);
                t->label = srv->len > 1
                    ? g_strdup_printf("%s · %s", server_label(s), (char *) subs->pdata[k])
                    : g_strdup(subs->pdata[k]);
                g_ptr_array_add(a, t);
            }
        }
    }
    if (scope != SCOPE_NEWS) {
        GPtrArray *fa = feeds_get();
        for (i = 0; i < fa->len; i++) {
            FeedConf *f = fa->pdata[i];
            Target   *t = g_new0(Target, 1);
            t->server = g_strdup(OTTER_FEEDS_ID);
            t->group = g_strdup(f->id);
            t->label = g_strdup(feeds_label(f->id));
            g_ptr_array_add(a, t);
        }
    }
    return a;
}

static void
stop_search(void)
{
    g_atomic_int_inc(&generation);
    dlg->running = FALSE;
    gtk_widget_set_sensitive(dlg->stop, FALSE);
    gtk_widget_set_sensitive(dlg->go, TRUE);
}

static void
on_go(GtkWidget *w, gpointer unused)
{
    const char *raw = gtk_entry_get_text(GTK_ENTRY(dlg->entry));
    char       *q = otter_fold(raw);
    Job        *j;

    g_strstrip(q);
    if (!*q) {
        g_free(q);
        return;
    }
    stop_search();
    gtk_list_store_clear(dlg->store);
    dlg->results = 0;
    g_free(dlg->query);
    dlg->query = g_strstrip(g_strdup(raw));

    j = g_new0(Job, 1);
    j->generation = g_atomic_int_get(&generation);
    j->q = q;
    j->field = gtk_combo_box_get_active(GTK_COMBO_BOX(dlg->field));
    j->targets = collect_targets(gtk_combo_box_get_active(GTK_COMBO_BOX(dlg->scope)));
    if (!j->targets->len) {
        gtk_label_set_text(GTK_LABEL(dlg->info),
                           _("There are no subscribed groups or feeds to search."));
        g_ptr_array_free(j->targets, TRUE);
        g_free(j->q);
        g_free(j);
        return;
    }
    dlg->running = TRUE;
    gtk_widget_set_sensitive(dlg->stop, TRUE);
    gtk_widget_set_sensitive(dlg->go, FALSE);
    gtk_label_set_text(GTK_LABEL(dlg->info), _("Searching…"));
    g_thread_unref(g_thread_new("otternews-buscar", search_thread, j));
}

static void
on_stop(GtkWidget *w, gpointer unused)
{
    stop_search();
    gtk_label_set_text(GTK_LABEL(dlg->info), _("Search stopped."));
}

static void
open_selected(void)
{
    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(dlg->view));
    GtkTreeModel     *m;
    GtkTreeIter       it;
    char             *sid, *grp, *root;

    if (!gtk_tree_selection_get_selected(sel, &m, &it))
        return;
    gtk_tree_model_get(m, &it, R_SERVER, &sid, R_GROUP, &grp, R_ROOT, &root, -1);
    dlg->func(sid, grp, root, dlg->query, dlg->data);
    g_free(sid);
    g_free(grp);
    g_free(root);
}

static void
on_row_activated(GtkTreeView *v, GtkTreePath *p, GtkTreeViewColumn *c, gpointer unused)
{
    open_selected();
}

static void
on_open(GtkWidget *w, gpointer unused)
{
    open_selected();
}

static void
on_field_changed(GtkWidget *w, gpointer unused)
{
    prefs.global_search_field = gtk_combo_box_get_active(GTK_COMBO_BOX(dlg->field));
    if (*gtk_entry_get_text(GTK_ENTRY(dlg->entry)))
        on_go(NULL, NULL);
}

static void
on_destroy(GtkWidget *w, gpointer unused)
{
    g_atomic_int_inc(&generation);
    g_free(dlg->query);
    g_free(dlg);
    dlg = NULL;      /* el hilo, si sigue, ve que no hay ventana y para */
}

static gboolean
on_key(GtkWidget *w, GdkEventKey *ev, gpointer unused)
{
    if (ev->keyval == GDK_KEY_Escape) {
        if (dlg->running)
            on_stop(NULL, NULL);
        else
            gtk_widget_destroy(dlg->win);
        return TRUE;
    }
    return FALSE;
}

static GtkTreeViewColumn *
text_column(GtkWidget *view, const char *title, int col, int sort, gboolean expand)
{
    GtkCellRenderer   *r = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(title, r, "text", col,
                                                                    NULL);
    g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
    gtk_tree_view_column_set_resizable(c, TRUE);
    gtk_tree_view_column_set_expand(c, expand);
    gtk_tree_view_column_set_sort_column_id(c, sort);
    gtk_tree_view_append_column(GTK_TREE_VIEW(view), c);
    return c;
}

void
searchdlg_show(GtkWindow *parent, const char *initial, SearchOpenFunc func, gpointer data)
{
    GtkWidget         *vbox, *row, *sw, *bb, *b, *lbl;
    GtkTreeViewColumn *c;

    if (dlg) {
        if (initial && *initial) {
            gtk_entry_set_text(GTK_ENTRY(dlg->entry), initial);
            on_go(NULL, NULL);
        }
        gtk_window_present(GTK_WINDOW(dlg->win));
        gtk_widget_grab_focus(dlg->entry);
        return;
    }
    dlg = g_new0(SearchDlg, 1);
    dlg->func = func;
    dlg->data = data;

    dlg->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(dlg->win), _("Find in All Groups and Feeds"));
    gtk_window_set_transient_for(GTK_WINDOW(dlg->win), parent);
    gtk_window_set_destroy_with_parent(GTK_WINDOW(dlg->win), TRUE);
    gtk_window_set_default_size(GTK_WINDOW(dlg->win), 760, 460);
    gtk_window_set_icon_name(GTK_WINDOW(dlg->win), "otternews");
    g_signal_connect(dlg->win, "destroy", G_CALLBACK(on_destroy), NULL);
    g_signal_connect(dlg->win, "key-press-event", G_CALLBACK(on_key), NULL);

    vbox = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vbox), 8);
    gtk_container_add(GTK_CONTAINER(dlg->win), vbox);

    row = gtk_hbox_new(FALSE, 6);
    lbl = gtk_label_new_with_mnemonic(_("_Find:"));
    gtk_box_pack_start(GTK_BOX(row), lbl, FALSE, FALSE, 0);
    dlg->entry = gtk_entry_new();
    gtk_label_set_mnemonic_widget(GTK_LABEL(lbl), dlg->entry);
    g_signal_connect(dlg->entry, "activate", G_CALLBACK(on_go), NULL);
    gtk_box_pack_start(GTK_BOX(row), dlg->entry, TRUE, TRUE, 0);
    dlg->field = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(dlg->field), _("in the subject"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(dlg->field), _("by author"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(dlg->field), _("in the text"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(dlg->field),
                             CLAMP(prefs.global_search_field, 0, 2));
    g_signal_connect(dlg->field, "changed", G_CALLBACK(on_field_changed), NULL);
    gtk_box_pack_start(GTK_BOX(row), dlg->field, FALSE, FALSE, 0);
    dlg->scope = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(dlg->scope), _("everywhere"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(dlg->scope), _("in the Usenet groups"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(dlg->scope), _("in the RSS feeds"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(dlg->scope), SCOPE_ALL);
    g_signal_connect(dlg->scope, "changed", G_CALLBACK(on_field_changed), NULL);
    gtk_box_pack_start(GTK_BOX(row), dlg->scope, FALSE, FALSE, 0);
    dlg->go = gtk_button_new_from_stock(GTK_STOCK_FIND);
    g_signal_connect(dlg->go, "clicked", G_CALLBACK(on_go), NULL);
    gtk_box_pack_start(GTK_BOX(row), dlg->go, FALSE, FALSE, 0);
    dlg->stop = gtk_button_new_from_stock(GTK_STOCK_STOP);
    gtk_widget_set_sensitive(dlg->stop, FALSE);
    g_signal_connect(dlg->stop, "clicked", G_CALLBACK(on_stop), NULL);
    gtk_box_pack_start(GTK_BOX(row), dlg->stop, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), row, FALSE, FALSE, 0);

    dlg->store = gtk_list_store_new(R_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                    G_TYPE_STRING, G_TYPE_INT64, G_TYPE_INT, G_TYPE_STRING,
                                    G_TYPE_STRING, G_TYPE_STRING);
    gtk_tree_sortable_set_sort_column_id(GTK_TREE_SORTABLE(dlg->store), R_DATE_SORT,
                                         GTK_SORT_DESCENDING);
    dlg->view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(dlg->store));
    g_object_unref(dlg->store);
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(dlg->view), TRUE);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(dlg->view), R_SUBJECT);
    c = text_column(dlg->view, _("Topic"), R_SUBJECT, R_SUBJECT, TRUE);
    gtk_tree_view_column_set_min_width(c, 200);
    c = text_column(dlg->view, _("Group or feed"), R_WHERE, R_WHERE, FALSE);
    gtk_tree_view_column_set_fixed_width(c, 150);
    gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
    c = text_column(dlg->view, _("Author"), R_AUTHOR, R_AUTHOR, FALSE);
    gtk_tree_view_column_set_fixed_width(c, 120);
    gtk_tree_view_column_set_sizing(c, GTK_TREE_VIEW_COLUMN_FIXED);
    text_column(dlg->view, _("Last activity"), R_DATE, R_DATE_SORT, FALSE);
    {
        GtkCellRenderer *r = gtk_cell_renderer_text_new();
        c = gtk_tree_view_column_new_with_attributes(_("Matches"), r, "text", R_HITS, NULL);
        g_object_set(r, "xalign", 1.0, NULL);
        gtk_tree_view_column_set_sort_column_id(c, R_HITS);
        gtk_tree_view_append_column(GTK_TREE_VIEW(dlg->view), c);
    }
    gtk_widget_set_tooltip_text(dlg->view, _("Double click opens the topic with the "
                                             "matches highlighted."));
    g_signal_connect(dlg->view, "row-activated", G_CALLBACK(on_row_activated), NULL);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), dlg->view);
    gtk_box_pack_start(GTK_BOX(vbox), sw, TRUE, TRUE, 0);

    row = gtk_hbox_new(FALSE, 6);
    dlg->info = gtk_label_new(_("Searches what is already downloaded: all the entries of "
                                "the feeds and, in Usenet, the headers and the messages "
                                "already read."));
    gtk_label_set_ellipsize(GTK_LABEL(dlg->info), PANGO_ELLIPSIZE_END);
    gtk_misc_set_alignment(GTK_MISC(dlg->info), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(row), dlg->info, TRUE, TRUE, 0);
    bb = gtk_hbutton_box_new();
    gtk_box_set_spacing(GTK_BOX(bb), 6);
    b = gtk_button_new_from_stock(GTK_STOCK_OPEN);
    g_signal_connect(b, "clicked", G_CALLBACK(on_open), NULL);
    gtk_container_add(GTK_CONTAINER(bb), b);
    b = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect_swapped(b, "clicked", G_CALLBACK(gtk_widget_destroy), dlg->win);
    gtk_container_add(GTK_CONTAINER(bb), b);
    gtk_box_pack_start(GTK_BOX(row), bb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vbox), row, FALSE, FALSE, 0);

    gtk_widget_show_all(dlg->win);
    gtk_widget_grab_focus(dlg->entry);
    if (initial && *initial) {
        gtk_entry_set_text(GTK_ENTRY(dlg->entry), initial);
        on_go(NULL, NULL);
    }
}
