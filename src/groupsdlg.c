/* groupsdlg.c - lista de grupos del servidor: búsqueda y suscripciones
 *
 * La lista sale de la caché (grupos.lista); si no está, o con el botón
 * «Actualizar lista», se pide al servidor (LIST ACTIVE + LIST NEWSGROUPS).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "groupsdlg.h"
#include "store.h"
#include "newsrc.h"
#include "sync.h"
#include "icons.h"
#include "i18n.h"

enum { C_SUB, C_NAME, C_DESC, C_COUNT, C_STATUS, C_KEY, C_TIP, C_N };

typedef struct {
    char              *sid;
    GtkWidget         *win, *view, *search, *only_subs, *info, *refresh;
    GtkListStore      *store;
    GtkTreeModel      *filter;
    GroupsChangedFunc  changed;
    gpointer           data;
    guint              search_timer;
    char              *query;
} GroupsDlg;

static GHashTable *open_dialogs;   /* sid → GroupsDlg* */

static char *
fold(const char *s)
{
    char *n = g_utf8_normalize(s ? s : "", -1, G_NORMALIZE_DEFAULT);
    char *f = g_utf8_casefold(n ? n : "", -1);
    GString *out = g_string_new(NULL);
    const char *p;
    for (p = f; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_type(c) != G_UNICODE_NON_SPACING_MARK)
            g_string_append_unichar(out, c);
    }
    g_free(n);
    g_free(f);
    return g_string_free(out, FALSE);
}

static void
set_info(GroupsDlg *gd, const char *fmt, ...)
{
    va_list ap;
    char   *s, *m;
    va_start(ap, fmt);
    s = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    m = g_markup_printf_escaped("<span size=\"small\" foreground=\"#6B7385\">%s</span>", s);
    gtk_label_set_markup(GTK_LABEL(gd->info), m);
    g_free(m);
    g_free(s);
}

static void
fill(GroupsDlg *gd)
{
    GPtrArray *l = store_load_grouplist(gd->sid);
    Newsrc    *nr = newsrc_get(gd->sid);
    guint      i, subs = 0;

    gtk_tree_view_set_model(GTK_TREE_VIEW(gd->view), NULL);   /* más rápido con miles */
    gtk_list_store_clear(gd->store);
    for (i = 0; i < l->len; i++) {
        GroupInfo  *g = l->pdata[i];
        GtkTreeIter it;
        char       *key, *k2, *count, *tip;
        gboolean    sub = newsrc_is_subscribed(nr, g->name);
        const char *st = g->status == 'm' ? "moderado" : g->status == 'n' ? _("read only")
                       : g->status == 'x' ? "cerrado" : "";
        k2 = g_strconcat(g->name, " ", g->desc, NULL);
        key = fold(k2);
        g_free(k2);
        count = g->high >= g->low && g->high > 0
                ? g_strdup_printf("%" G_GINT64_FORMAT, g->high - g->low + 1) : g_strdup("0");
        tip = g_markup_printf_escaped("<b>%s</b>%s%s", g->name, *g->desc ? "\n" : "", g->desc);
        gtk_list_store_append(gd->store, &it);
        gtk_list_store_set(gd->store, &it, C_SUB, sub, C_NAME, g->name, C_DESC, g->desc,
                           C_COUNT, count, C_STATUS, st, C_KEY, key, C_TIP, tip, -1);
        g_free(tip);
        subs += sub;
        g_free(key);
        g_free(count);
    }
    gtk_tree_view_set_model(GTK_TREE_VIEW(gd->view), gd->filter);
    gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(gd->filter));
    if (l->len)
        set_info(gd, ngettext("%u groups on the server, %u subscribed.",
                              "%u groups on the server, %u subscribed.", subs), l->len, subs);
    else
        set_info(gd, _("The list of groups of this server is not here yet."));
    g_ptr_array_free(l, TRUE);
}

static gboolean
visible(GtkTreeModel *m, GtkTreeIter *it, gpointer data)
{
    GroupsDlg *gd = data;
    gboolean   sub, ok = TRUE;
    char      *key;

    gtk_tree_model_get(m, it, C_SUB, &sub, C_KEY, &key, -1);
    if (gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(gd->only_subs)) && !sub)
        ok = FALSE;
    if (ok && gd->query && *gd->query) {
        /* todas las palabras tienen que estar */
        char **w = g_strsplit(gd->query, " ", -1);
        int    i;
        for (i = 0; w[i] && ok; i++)
            if (*w[i] && (!key || !strstr(key, w[i])))
                ok = FALSE;
        g_strfreev(w);
    }
    g_free(key);
    return ok;
}

static gboolean
do_search(gpointer data)
{
    GroupsDlg *gd = data;
    gd->search_timer = 0;
    g_free(gd->query);
    gd->query = fold(gtk_entry_get_text(GTK_ENTRY(gd->search)));
    g_strstrip(gd->query);
    gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(gd->filter));
    return FALSE;
}

static void
on_search(GtkWidget *w, GroupsDlg *gd)
{
    if (gd->search_timer)
        g_source_remove(gd->search_timer);
    gd->search_timer = g_timeout_add(200, do_search, gd);
}

static void
on_only_subs(GtkWidget *w, GroupsDlg *gd)
{
    gtk_tree_model_filter_refilter(GTK_TREE_MODEL_FILTER(gd->filter));
}

static void
toggle_path(GroupsDlg *gd, GtkTreePath *fpath)
{
    GtkTreeIter fit, it;
    gboolean    sub;
    char       *name;

    if (!gtk_tree_model_get_iter(gd->filter, &fit, fpath))
        return;
    gtk_tree_model_filter_convert_iter_to_child_iter(GTK_TREE_MODEL_FILTER(gd->filter), &it, &fit);
    gtk_tree_model_get(GTK_TREE_MODEL(gd->store), &it, C_SUB, &sub, C_NAME, &name, -1);
    sub = !sub;
    gtk_list_store_set(gd->store, &it, C_SUB, sub, -1);
    newsrc_set_subscribed(newsrc_get(gd->sid), name, sub);
    set_info(gd, sub ? _("You subscribed to %s.") : _("You are no longer subscribed to %s."), name);
    if (gd->changed)
        gd->changed(gd->sid, name, sub, gd->data);
    g_free(name);
}

static void
on_toggled(GtkCellRendererToggle *r, char *path, GroupsDlg *gd)
{
    GtkTreePath *p = gtk_tree_path_new_from_string(path);
    toggle_path(gd, p);
    gtk_tree_path_free(p);
}

static void
on_activated(GtkTreeView *v, GtkTreePath *p, GtkTreeViewColumn *c, GroupsDlg *gd)
{
    toggle_path(gd, p);
}

static void
on_refresh(GtkWidget *w, GroupsDlg *gd)
{
    gtk_widget_set_sensitive(gd->refresh, FALSE);
    set_info(gd, _("Asking the server for the list…"));
    sync_list_groups(gd->sid);
}

static void
on_sync_event(const SyncEvent *ev, gpointer data)
{
    GroupsDlg *gd = data;
    if (g_strcmp0(ev->server, gd->sid) != 0)
        return;
    if (ev->type == SYNC_EV_GROUPLIST) {
        gtk_widget_set_sensitive(gd->refresh, TRUE);
        fill(gd);
    } else if (ev->type == SYNC_EV_STATUS && !gtk_widget_get_sensitive(gd->refresh)) {
        set_info(gd, "%s", ev->text);
    } else if ((ev->type == SYNC_EV_ERROR || ev->type == SYNC_EV_AUTH_ERROR ||
                ev->type == SYNC_EV_CERT_ERROR) && !gtk_widget_get_sensitive(gd->refresh)) {
        gtk_widget_set_sensitive(gd->refresh, TRUE);
        set_info(gd, _("Could not download the list: %s"), ev->text);
    }
}

static void
on_destroy(GtkWidget *w, GroupsDlg *gd)
{
    sync_remove_listener(on_sync_event, gd);
    if (gd->search_timer)
        g_source_remove(gd->search_timer);
    g_hash_table_remove(open_dialogs, gd->sid);
    g_object_unref(gd->filter);
    g_object_unref(gd->store);
    g_free(gd->query);
    g_free(gd->sid);
    g_free(gd);
}

static void
on_close(GtkWidget *w, GroupsDlg *gd)
{
    gtk_widget_destroy(gd->win);
}

static GtkTreeViewColumn *
text_col(GroupsDlg *gd, const char *title, int col, gboolean expand)
{
    GtkCellRenderer   *r = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *c = gtk_tree_view_column_new_with_attributes(title, r, "text", col, NULL);
    gtk_tree_view_column_set_resizable(c, TRUE);
    if (expand) {
        g_object_set(r, "ellipsize", PANGO_ELLIPSIZE_END, NULL);
        gtk_tree_view_column_set_expand(c, TRUE);
    }
    gtk_tree_view_append_column(GTK_TREE_VIEW(gd->view), c);
    return c;
}

void
groupsdlg_open(GtkWindow *parent, const Server *s, GroupsChangedFunc changed, gpointer data)
{
    GroupsDlg         *gd;
    GtkWidget         *vb, *hb, *sw, *bb, *b, *l;
    GtkCellRenderer   *r;
    GtkTreeViewColumn *c;
    char              *title;

    if (!open_dialogs)
        open_dialogs = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    gd = g_hash_table_lookup(open_dialogs, s->id);
    if (gd) {
        gtk_window_present(GTK_WINDOW(gd->win));
        return;
    }
    gd = g_new0(GroupsDlg, 1);
    gd->sid = g_strdup(s->id);
    gd->changed = changed;
    gd->data = data;
    g_hash_table_insert(open_dialogs, g_strdup(s->id), gd);

    gd->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    title = g_strdup_printf(_("Groups of %s"), server_label(s));
    gtk_window_set_title(GTK_WINDOW(gd->win), title);
    g_free(title);
    gtk_window_set_transient_for(GTK_WINDOW(gd->win), parent);
    gtk_window_set_default_size(GTK_WINDOW(gd->win), 720, 520);
    gtk_window_set_icon_name(GTK_WINDOW(gd->win), "otternews");

    vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    gtk_container_add(GTK_CONTAINER(gd->win), vb);

    hb = gtk_hbox_new(FALSE, 6);
    l = gtk_label_new_with_mnemonic(_("_Search:"));
    gtk_box_pack_start(GTK_BOX(hb), l, FALSE, FALSE, 0);
    gd->search = gtk_entry_new();
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), gd->search);
    gtk_widget_set_tooltip_text(gd->search, _("Searches the name and the description"));
    g_signal_connect(gd->search, "changed", G_CALLBACK(on_search), gd);
    gtk_box_pack_start(GTK_BOX(hb), gd->search, TRUE, TRUE, 0);
    gd->only_subs = gtk_check_button_new_with_mnemonic(_("Only _subscribed"));
    g_signal_connect(gd->only_subs, "toggled", G_CALLBACK(on_only_subs), gd);
    gtk_box_pack_start(GTK_BOX(hb), gd->only_subs, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);

    gd->store = gtk_list_store_new(C_N, G_TYPE_BOOLEAN, G_TYPE_STRING, G_TYPE_STRING,
                                   G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    gd->filter = gtk_tree_model_filter_new(GTK_TREE_MODEL(gd->store), NULL);
    gtk_tree_model_filter_set_visible_func(GTK_TREE_MODEL_FILTER(gd->filter), visible, gd, NULL);
    gd->view = gtk_tree_view_new_with_model(gd->filter);
    gtk_tree_view_set_rules_hint(GTK_TREE_VIEW(gd->view), TRUE);
    gtk_tree_view_set_tooltip_column(GTK_TREE_VIEW(gd->view), C_TIP);
    r = gtk_cell_renderer_toggle_new();
    g_signal_connect(r, "toggled", G_CALLBACK(on_toggled), gd);
    c = gtk_tree_view_column_new_with_attributes(_("Subscribed"), r, "active", C_SUB, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(gd->view), c);
    c = text_col(gd, _("Group"), C_NAME, FALSE);
    gtk_tree_view_column_set_min_width(c, 160);
    text_col(gd, _("Description"), C_DESC, TRUE);
    {
        GList *cells;
        c = text_col(gd, _("Articles"), C_COUNT, FALSE);
        cells = gtk_cell_layout_get_cells(GTK_CELL_LAYOUT(c));
        g_object_set(cells->data, "xalign", 1.0, NULL);
        g_list_free(cells);
    }
    text_col(gd, _("Status"), C_STATUS, FALSE);
    g_signal_connect(gd->view, "row-activated", G_CALLBACK(on_activated), gd);
    gtk_tree_view_set_search_column(GTK_TREE_VIEW(gd->view), C_NAME);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), gd->view);
    gtk_box_pack_start(GTK_BOX(vb), sw, TRUE, TRUE, 0);

    hb = gtk_hbox_new(FALSE, 6);
    gd->info = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(gd->info), 0, 0.5);
    gtk_label_set_ellipsize(GTK_LABEL(gd->info), PANGO_ELLIPSIZE_END);
    gtk_box_pack_start(GTK_BOX(hb), gd->info, TRUE, TRUE, 0);
    bb = gtk_hbutton_box_new();
    gtk_box_set_spacing(GTK_BOX(bb), 6);
    gd->refresh = gtk_button_new_with_mnemonic(_("_Refresh List"));
    gtk_button_set_image(GTK_BUTTON(gd->refresh),
                         gtk_image_new_from_stock(GTK_STOCK_REFRESH, GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_tooltip_text(gd->refresh, _("Ask the server for the whole list again"));
    g_signal_connect(gd->refresh, "clicked", G_CALLBACK(on_refresh), gd);
    gtk_container_add(GTK_CONTAINER(bb), gd->refresh);
    b = gtk_button_new_from_stock(GTK_STOCK_CLOSE);
    g_signal_connect(b, "clicked", G_CALLBACK(on_close), gd);
    gtk_container_add(GTK_CONTAINER(bb), b);
    gtk_box_pack_start(GTK_BOX(hb), bb, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);

    g_signal_connect(gd->win, "destroy", G_CALLBACK(on_destroy), gd);
    sync_add_listener(on_sync_event, gd);
    fill(gd);
    gtk_widget_show_all(gd->win);
    gtk_widget_grab_focus(gd->search);
    if (!store_has_grouplist(gd->sid))
        on_refresh(NULL, gd);
}
