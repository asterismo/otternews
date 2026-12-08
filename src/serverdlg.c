/* serverdlg.c - servidores: lista, alta y edición (con «Probar conexión»)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "serverdlg.h"
#include "sync.h"
#include "i18n.h"

typedef struct {
    GtkWidget  *dialog, *preset, *preset_note;
    GtkWidget  *name, *host, *security, *port, *user, *pass, *remember, *warn;
    GtkWidget  *fullname, *email, *org, *signature;
    GtkWidget  *test, *result;
    char       *tls_fpr;
    int         last_sec;
    gboolean    closed;
    int         refs;
} Editor;

static void
editor_unref(Editor *e)
{
    if (--e->refs > 0)
        return;
    g_free(e->tls_fpr);
    g_free(e);
}

static GtkWidget *
row(GtkWidget *table, int r, const char *label, GtkWidget *w, const char *hint)
{
    GtkWidget *l = gtk_label_new_with_mnemonic(label);
    gtk_misc_set_alignment(GTK_MISC(l), 1, 0.5);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), w);
    gtk_table_attach(GTK_TABLE(table), l, 0, 1, r, r + 1, GTK_FILL, GTK_FILL, 0, 0);
    if (hint) {
        GtkWidget *box = gtk_vbox_new(FALSE, 1), *h = gtk_label_new(NULL);
        char      *m = g_markup_printf_escaped("<span size=\"small\" foreground=\"#6B7385\">%s"
                                               "</span>", hint);
        gtk_label_set_markup(GTK_LABEL(h), m);
        gtk_label_set_line_wrap(GTK_LABEL(h), TRUE);
        gtk_misc_set_alignment(GTK_MISC(h), 0, 0.5);
        g_free(m);
        gtk_box_pack_start(GTK_BOX(box), w, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(box), h, FALSE, FALSE, 0);
        w = box;
    }
    gtk_table_attach(GTK_TABLE(table), w, 1, 2, r, r + 1, GTK_EXPAND | GTK_FILL, 0, 0, 0);
    return w;
}

static GtkWidget *
new_table(int rows)
{
    GtkWidget *t = gtk_table_new(rows, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(t), 6);
    gtk_table_set_col_spacings(GTK_TABLE(t), 10);
    gtk_container_set_border_width(GTK_CONTAINER(t), 10);
    return t;
}

static void
update_warning(Editor *e)
{
    int         sec = gtk_combo_box_get_active(GTK_COMBO_BOX(e->security));
    const char *u = gtk_entry_get_text(GTK_ENTRY(e->user));
    if (sec == SEC_NONE && *u)
        gtk_label_set_markup(GTK_LABEL(e->warn),
            _("<span foreground=\"#E63946\">Unencrypted, the user name and "
              "password travel in plain view of anyone on the "
              "network.</span>"));
    else if (sec == SEC_NONE)
        gtk_label_set_markup(GTK_LABEL(e->warn),
            _("<span size=\"small\" foreground=\"#6B7385\">Unencrypted: "
              "fine for servers that do not ask for a password.</span>"));
    else
        gtk_label_set_text(GTK_LABEL(e->warn), "");
}

static void
on_security_changed(GtkComboBox *c, Editor *e)
{
    int sec = gtk_combo_box_get_active(c);
    int port = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(e->port));
    /* si el puerto era el de siempre, pasar al de la nueva seguridad */
    if (port == server_default_port(e->last_sec))
        gtk_spin_button_set_value(GTK_SPIN_BUTTON(e->port), server_default_port(sec));
    e->last_sec = sec;
    update_warning(e);
}

static void
on_preset_changed(GtkComboBox *c, Editor *e)
{
    int                 i = gtk_combo_box_get_active(c);
    guint               n;
    const ServerPreset *p = server_presets(&n);
    char               *m;

    if (i <= 0 || (guint) i > n) {
        gtk_label_set_text(GTK_LABEL(e->preset_note), "");
        return;
    }
    p += i - 1;
    gtk_entry_set_text(GTK_ENTRY(e->name), p->name);
    gtk_entry_set_text(GTK_ENTRY(e->host), p->host);
    e->last_sec = p->security;
    gtk_combo_box_set_active(GTK_COMBO_BOX(e->security), p->security);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(e->port), p->port);
    m = g_markup_printf_escaped("<span size=\"small\">%s</span>", _(p->note));
    gtk_label_set_markup(GTK_LABEL(e->preset_note), m);
    g_free(m);
    if (!p->anonymous)
        gtk_widget_grab_focus(e->user);
}

/* Si se escribe otro servidor a mano, la lista vuelve a «Otro» */
static void
on_host_changed(GtkEditable *ed, Editor *e)
{
    int                 i;
    guint               n;
    const ServerPreset *p = server_presets(&n);
    if (!e->preset)
        return;
    i = gtk_combo_box_get_active(GTK_COMBO_BOX(e->preset));
    if (i > 0 && (guint) i <= n &&
        g_ascii_strcasecmp(gtk_entry_get_text(GTK_ENTRY(e->host)), p[i - 1].host) != 0)
        gtk_combo_box_set_active(GTK_COMBO_BOX(e->preset), 0);
}

static void
on_user_changed(GtkEditable *ed, Editor *e)
{
    update_warning(e);
}

static char *
text_of(GtkWidget *entry)
{
    return g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(entry))));
}

/* Los datos del formulario en 's' */
static void
read_form(Editor *e, Server *s)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(e->signature));
    GtkTextIter    a, z;

    g_free(s->name); s->name = text_of(e->name);
    g_free(s->host); s->host = text_of(e->host);
    s->security = gtk_combo_box_get_active(GTK_COMBO_BOX(e->security));
    s->port = gtk_spin_button_get_value_as_int(GTK_SPIN_BUTTON(e->port));
    g_free(s->user); s->user = text_of(e->user);
    if (s->password) {
        memset(s->password, 0, strlen(s->password));
        g_free(s->password);
    }
    s->password = g_strdup(gtk_entry_get_text(GTK_ENTRY(e->pass)));
    if (!*s->password) {
        g_free(s->password);
        s->password = NULL;
    }
    s->remember_password = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(e->remember));
    g_free(s->tls_fpr); s->tls_fpr = g_strdup(e->tls_fpr);
    g_free(s->fullname); s->fullname = text_of(e->fullname);
    g_free(s->email); s->email = text_of(e->email);
    g_free(s->organization); s->organization = text_of(e->org);
    gtk_text_buffer_get_bounds(b, &a, &z);
    g_free(s->signature);
    s->signature = gtk_text_buffer_get_text(b, &a, &z, FALSE);
    g_strchomp(s->signature);
}

static void run_test(Editor *e);

static void
on_test_done(const SyncTestResult *r, gpointer data)
{
    Editor *e = data;
    char   *m;

    if (e->closed) {
        editor_unref(e);
        return;
    }
    gtk_widget_set_sensitive(e->test, TRUE);
    if (r->ok && r->used_sec != gtk_combo_box_get_active(GTK_COMBO_BOX(e->security))) {
        e->last_sec = r->used_sec;
        gtk_combo_box_set_active(GTK_COMBO_BOX(e->security), r->used_sec);
    }
    {
        /* la primera línea en negrita; el resto (saludo, capacidades) chico */
        const char *nl = strchr(r->text, '\n');
        char       *first = nl ? g_strndup(r->text, nl - r->text) : g_strdup(r->text);
        m = g_markup_printf_escaped("<span foreground=\"%s\"><b>%s %s</b></span>"
                                    "<span size=\"small\" foreground=\"#6B7385\">%s</span>",
                                    r->ok ? "#2B7A3D" : "#E63946", r->ok ? "✔" : "✘",
                                    first, nl ? nl : "");
        g_free(first);
    }
    gtk_label_set_markup(GTK_LABEL(e->result), m);
    g_free(m);

    if (r->cert_error && r->cert_fpr) {
        GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(e->dialog), GTK_DIALOG_MODAL,
                                              GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                              _("The server's certificate is not trusted"));
        int        resp;
        char      *fpr = otter_pretty_fingerprint(r->cert_fpr);
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
            _("%s\nSHA-256 fingerprint:\n%s\n\nTrust this particular certificate?"),
            r->cert_info ? r->cert_info : "", fpr);
        g_free(fpr);
        gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                               _("_Accept This Certificate"), GTK_RESPONSE_ACCEPT, NULL);
        resp = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        if (resp == GTK_RESPONSE_ACCEPT && !e->closed) {
            g_free(e->tls_fpr);
            e->tls_fpr = g_strdup(r->cert_fpr);
            editor_unref(e);
            run_test(e);
            return;
        }
    }
    editor_unref(e);
}

static void
run_test(Editor *e)
{
    Server *s = server_new();
    read_form(e, s);
    if (!*s->host) {
        gtk_label_set_text(GTK_LABEL(e->result), _("The server name is missing."));
        server_free(s);
        return;
    }
    gtk_widget_set_sensitive(e->test, FALSE);
    gtk_label_set_markup(GTK_LABEL(e->result), _("<i>Testing…</i>"));
    e->refs++;
    sync_test_connection(s, on_test_done, e);
    server_free(s);
}

static void
on_test(GtkWidget *w, Editor *e)
{
    run_test(e);
}

static void
on_dialog_destroy(GtkWidget *w, Editor *e)
{
    e->closed = TRUE;
}

static gboolean
edit_dialog(GtkWindow *parent, Server *s, const char *title)
{
    Editor        *e = g_new0(Editor, 1);
    GtkWidget     *nb, *t, *sw, *hb, *l, *page;
    GtkTextBuffer *b;
    gboolean       ok = FALSE;
    int            r;

    e->refs = 1;
    e->tls_fpr = g_strdup(s->tls_fpr);
    e->dialog = gtk_dialog_new_with_buttons(title, parent, GTK_DIALOG_MODAL,
                                            GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                            GTK_STOCK_OK, GTK_RESPONSE_OK, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(e->dialog), GTK_RESPONSE_OK);
    gtk_window_set_default_size(GTK_WINDOW(e->dialog), 520, -1);
    g_signal_connect(e->dialog, "destroy", G_CALLBACK(on_dialog_destroy), e);
    nb = gtk_notebook_new();
    gtk_container_set_border_width(GTK_CONTAINER(nb), 6);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(e->dialog))), nb,
                       TRUE, TRUE, 0);

    /* ---- Servidor ---- */
    t = new_table(9);
    if (!s->host || !*s->host) {
        /* alta: se puede elegir un servidor conocido */
        GtkWidget *vb = gtk_vbox_new(FALSE, 4), *hb2 = gtk_hbox_new(FALSE, 8);
        guint      np, k;
        const ServerPreset *pr = server_presets(&np);
        GtkWidget *pl = gtk_label_new_with_mnemonic(_("_Known server:"));
        e->preset = gtk_combo_box_new_text();
        gtk_combo_box_append_text(GTK_COMBO_BOX(e->preset), _("Other (enter the details)"));
        for (k = 0; k < np; k++)
            gtk_combo_box_append_text(GTK_COMBO_BOX(e->preset), _(pr[k].label));
        gtk_combo_box_set_active(GTK_COMBO_BOX(e->preset), 0);
        gtk_label_set_mnemonic_widget(GTK_LABEL(pl), e->preset);
        gtk_box_pack_start(GTK_BOX(hb2), pl, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(hb2), e->preset, TRUE, TRUE, 0);
        gtk_box_pack_start(GTK_BOX(vb), hb2, FALSE, FALSE, 0);
        e->preset_note = gtk_label_new(NULL);
        gtk_label_set_line_wrap(GTK_LABEL(e->preset_note), TRUE);
        gtk_misc_set_alignment(GTK_MISC(e->preset_note), 0, 0.5);
        gtk_box_pack_start(GTK_BOX(vb), e->preset_note, FALSE, FALSE, 0);
        gtk_box_pack_start(GTK_BOX(vb), gtk_hseparator_new(), FALSE, FALSE, 4);
        gtk_box_pack_start(GTK_BOX(vb), t, TRUE, TRUE, 0);
        gtk_container_set_border_width(GTK_CONTAINER(vb), 10);
        gtk_container_set_border_width(GTK_CONTAINER(t), 0);
        page = vb;
    } else {
        page = t;
    }
    e->name = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e->name), s->name ? s->name : "");
    row(t, 0, _("_Name:"), e->name, _("How it appears in the list (optional)."));
    e->host = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e->host), s->host ? s->host : "");
    gtk_entry_set_activates_default(GTK_ENTRY(e->host), TRUE);
    row(t, 1, _("_Server:"), e->host, _("For example news.tilde.club or "
                                       "news.eternal-september.org"));
    e->security = gtk_combo_box_new_text();
    gtk_combo_box_append_text(GTK_COMBO_BOX(e->security), _("SSL/TLS (recommended, port 563)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(e->security), _("STARTTLS (port 119)"));
    gtk_combo_box_append_text(GTK_COMBO_BOX(e->security), _("Unencrypted (port 119)"));
    gtk_combo_box_set_active(GTK_COMBO_BOX(e->security), s->security);
    e->last_sec = s->security;
    row(t, 2, _("S_ecurity:"), e->security, NULL);
    e->port = gtk_spin_button_new_with_range(1, 65535, 1);
    gtk_spin_button_set_value(GTK_SPIN_BUTTON(e->port), s->port);
    hb = gtk_hbox_new(FALSE, 0);
    gtk_box_pack_start(GTK_BOX(hb), e->port, FALSE, FALSE, 0);
    row(t, 3, _("_Port:"), hb, NULL);
    e->user = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e->user), s->user ? s->user : "");
    row(t, 4, _("_User:"), e->user, _("Empty if the server does not ask you to log in."));
    e->pass = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(e->pass), FALSE);
    gtk_entry_set_text(GTK_ENTRY(e->pass), s->password ? s->password : "");
    row(t, 5, _("Pass_word:"), e->pass, NULL);
    e->remember = gtk_check_button_new_with_mnemonic(
        _("_Remember the password (in ~/.config/otternews/passwords, permissions 0600)"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(e->remember), s->remember_password);
    gtk_table_attach(GTK_TABLE(t), e->remember, 1, 2, 6, 7, GTK_FILL, 0, 0, 0);
    e->warn = gtk_label_new(NULL);
    gtk_label_set_line_wrap(GTK_LABEL(e->warn), TRUE);
    gtk_misc_set_alignment(GTK_MISC(e->warn), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), e->warn, 1, 2, 7, 8, GTK_FILL, 0, 0, 0);
    hb = gtk_hbox_new(FALSE, 8);
    e->test = gtk_button_new_with_mnemonic(_("_Test Connection"));
    gtk_button_set_image(GTK_BUTTON(e->test),
                         gtk_image_new_from_stock(GTK_STOCK_CONNECT, GTK_ICON_SIZE_BUTTON));
    g_signal_connect(e->test, "clicked", G_CALLBACK(on_test), e);
    {
        GtkWidget *al = gtk_alignment_new(0, 0, 0, 0);
        gtk_container_add(GTK_CONTAINER(al), e->test);
        gtk_box_pack_start(GTK_BOX(hb), al, FALSE, FALSE, 0);
    }
    e->result = gtk_label_new(NULL);
    gtk_label_set_line_wrap(GTK_LABEL(e->result), TRUE);
    gtk_label_set_selectable(GTK_LABEL(e->result), TRUE);
    gtk_misc_set_alignment(GTK_MISC(e->result), 0, 0.5);
    gtk_widget_set_size_request(e->result, 300, -1);
    gtk_box_pack_start(GTK_BOX(hb), e->result, TRUE, TRUE, 0);
    gtk_table_attach(GTK_TABLE(t), hb, 0, 2, 8, 9, GTK_FILL, 0, 0, 4);
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), page, gtk_label_new(_("Server")));
    g_signal_connect(e->security, "changed", G_CALLBACK(on_security_changed), e);
    if (e->preset) {
        g_signal_connect(e->preset, "changed", G_CALLBACK(on_preset_changed), e);
        g_signal_connect(e->host, "changed", G_CALLBACK(on_host_changed), e);
    }
    g_signal_connect(e->user, "changed", G_CALLBACK(on_user_changed), e);
    update_warning(e);

    /* ---- Identidad ---- */
    t = new_table(5);
    l = gtk_label_new(NULL);
    gtk_label_set_markup(GTK_LABEL(l), _("<span size=\"small\">This is how "
                                         "you sign what you post on this "
                                         "server. Note: the name and email "
                                         "are visible to everyone, and "
                                         "they are archived.</span>"));
    gtk_label_set_line_wrap(GTK_LABEL(l), TRUE);
    gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
    gtk_table_attach(GTK_TABLE(t), l, 0, 2, 0, 1, GTK_FILL, 0, 0, 4);
    e->fullname = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e->fullname), s->fullname ? s->fullname : "");
    row(t, 1, _("_Name:"), e->fullname, NULL);
    e->email = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e->email), s->email ? s->email : "");
    row(t, 2, _("_Email:"), e->email,
        _("Needed to post. You can use an address just for Usenet."));
    e->org = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(e->org), s->organization ? s->organization : "");
    row(t, 3, _("_Organization:"), e->org, _("Optional, for example the name of your tilde."));
    e->signature = gtk_text_view_new();
    b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(e->signature));
    gtk_text_buffer_set_text(b, s->signature ? s->signature : "", -1);
    {
        PangoFontDescription *f = pango_font_description_from_string("Monospace");
        gtk_widget_modify_font(e->signature, f);
        pango_font_description_free(f);
    }
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_widget_set_size_request(sw, -1, 90);
    gtk_container_add(GTK_CONTAINER(sw), e->signature);
    row(t, 4, _("Si_gnature:"), sw, _("Goes at the end of each message, after “-- "
                               "”. Better not longer than 4 lines."));
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), t, gtk_label_new(_("Identity")));

    gtk_widget_show_all(e->dialog);
    gtk_widget_grab_focus(e->preset ? e->preset : e->host);
    for (;;) {
        r = gtk_dialog_run(GTK_DIALOG(e->dialog));
        if (r != GTK_RESPONSE_OK)
            break;
        if (!*gtk_entry_get_text(GTK_ENTRY(e->host))) {
            gtk_notebook_set_current_page(GTK_NOTEBOOK(nb), 0);
            gtk_label_set_text(GTK_LABEL(e->result), _("The server name is missing."));
            gtk_widget_grab_focus(e->host);
            continue;
        }
        read_form(e, s);
        ok = TRUE;
        break;
    }
    gtk_widget_destroy(e->dialog);
    editor_unref(e);
    return ok;
}

Server *
serverdlg_add(GtkWindow *parent)
{
    Server *s = server_new();
    GError *err = NULL;

    if (!edit_dialog(parent, s, _("Add News Server"))) {
        server_free(s);
        return NULL;
    }
    servers_add(s);
    if (!servers_save(&err)) {
        g_warning("%s", err->message);
        g_error_free(err);
    }
    return s;
}

gboolean
serverdlg_edit(GtkWindow *parent, Server *s)
{
    GError *err = NULL;
    if (!edit_dialog(parent, s, _("Edit Server")))
        return FALSE;
    if (!servers_save(&err)) {
        g_warning("%s", err->message);
        g_error_free(err);
    }
    return TRUE;
}

/* ---------- lista ---------- */

enum { L_NAME, L_DETAIL, L_ID, L_N };

typedef struct {
    GtkWidget          *dialog, *view, *edit, *remove;
    GtkListStore       *store;
    ServersChangedFunc  changed;
    gpointer            data;
} ListDlg;

static void
fill_list(ListDlg *ld)
{
    GPtrArray *a = servers_get();
    guint      i;

    gtk_list_store_clear(ld->store);
    for (i = 0; i < a->len; i++) {
        Server     *s = a->pdata[i];
        GtkTreeIter it;
        char       *name = g_markup_printf_escaped("<b>%s</b>", server_label(s));
        char       *det = g_strdup_printf("%s:%d · %s%s%s", s->host, s->port,
                                          server_security_name(s->security),
                                          s->user && *s->user ? " · " : "",
                                          s->user && *s->user ? s->user : "");
        gtk_list_store_append(ld->store, &it);
        gtk_list_store_set(ld->store, &it, L_NAME, name, L_DETAIL, det, L_ID, s->id, -1);
        g_free(name);
        g_free(det);
    }
}

static Server *
selected(ListDlg *ld)
{
    GtkTreeModel *m;
    GtkTreeIter   it;
    char         *id;
    Server       *s;
    if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(ld->view)),
                                         &m, &it))
        return NULL;
    gtk_tree_model_get(m, &it, L_ID, &id, -1);
    s = servers_find(id);
    g_free(id);
    return s;
}

static void
on_sel(GtkTreeSelection *sel, ListDlg *ld)
{
    gboolean any = selected(ld) != NULL;
    gtk_widget_set_sensitive(ld->edit, any);
    gtk_widget_set_sensitive(ld->remove, any);
}

static void
on_add(GtkWidget *w, ListDlg *ld)
{
    if (serverdlg_add(GTK_WINDOW(ld->dialog))) {
        fill_list(ld);
        ld->changed(NULL, ld->data);
    }
}

static void
on_edit(GtkWidget *w, ListDlg *ld)
{
    Server *s = selected(ld);
    if (s && serverdlg_edit(GTK_WINDOW(ld->dialog), s)) {
        fill_list(ld);
        ld->changed(NULL, ld->data);
    }
}

static void
on_row_activated(GtkTreeView *v, GtkTreePath *p, GtkTreeViewColumn *c, ListDlg *ld)
{
    on_edit(NULL, ld);
}

static void
on_remove(GtkWidget *w, ListDlg *ld)
{
    Server    *s = selected(ld);
    GtkWidget *d;
    char      *id;

    if (!s)
        return;
    d = gtk_message_dialog_new(GTK_WINDOW(ld->dialog), GTK_DIALOG_MODAL,
                               GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                               _("Remove the server “%s”?"), server_label(s));
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        _("Its subscriptions, read marks and message cache are deleted "
          "too. This cannot be undone."));
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           GTK_STOCK_REMOVE, GTK_RESPONSE_ACCEPT, NULL);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        id = g_strdup(s->id);
        servers_remove(s);
        servers_save(NULL);
        fill_list(ld);
        ld->changed(id, ld->data);
        g_free(id);
    }
    gtk_widget_destroy(d);
}

void
serverdlg_list(GtkWindow *parent, ServersChangedFunc changed, gpointer data)
{
    ListDlg           *ld = g_new0(ListDlg, 1);
    GtkWidget         *hb, *bb, *sw, *b;
    GtkCellRenderer   *r;
    GtkTreeViewColumn *c;

    ld->changed = changed;
    ld->data = data;
    ld->dialog = gtk_dialog_new_with_buttons(_("News Servers"), parent, GTK_DIALOG_MODAL,
                                             GTK_STOCK_CLOSE, GTK_RESPONSE_CLOSE, NULL);
    gtk_window_set_default_size(GTK_WINDOW(ld->dialog), 520, 300);
    hb = gtk_hbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(hb), 8);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(ld->dialog))), hb,
                       TRUE, TRUE, 0);

    ld->store = gtk_list_store_new(L_N, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    ld->view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(ld->store));
    gtk_tree_view_set_headers_visible(GTK_TREE_VIEW(ld->view), FALSE);
    c = gtk_tree_view_column_new();
    r = gtk_cell_renderer_text_new();
    gtk_tree_view_column_pack_start(c, r, FALSE);
    gtk_tree_view_column_add_attribute(c, r, "markup", L_NAME);
    r = gtk_cell_renderer_text_new();
    g_object_set(r, "foreground", "#6B7385", NULL);
    gtk_tree_view_column_pack_start(c, r, TRUE);
    gtk_tree_view_column_add_attribute(c, r, "text", L_DETAIL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(ld->view), c);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), ld->view);
    gtk_box_pack_start(GTK_BOX(hb), sw, TRUE, TRUE, 0);

    bb = gtk_vbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_START);
    gtk_box_set_spacing(GTK_BOX(bb), 6);
    b = gtk_button_new_from_stock(GTK_STOCK_ADD);
    g_signal_connect(b, "clicked", G_CALLBACK(on_add), ld);
    gtk_container_add(GTK_CONTAINER(bb), b);
    ld->edit = gtk_button_new_from_stock(GTK_STOCK_EDIT);
    g_signal_connect(ld->edit, "clicked", G_CALLBACK(on_edit), ld);
    gtk_container_add(GTK_CONTAINER(bb), ld->edit);
    ld->remove = gtk_button_new_from_stock(GTK_STOCK_REMOVE);
    g_signal_connect(ld->remove, "clicked", G_CALLBACK(on_remove), ld);
    gtk_container_add(GTK_CONTAINER(bb), ld->remove);
    gtk_box_pack_start(GTK_BOX(hb), bb, FALSE, FALSE, 0);

    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(ld->view)), "changed",
                     G_CALLBACK(on_sel), ld);
    g_signal_connect(ld->view, "row-activated", G_CALLBACK(on_row_activated), ld);
    fill_list(ld);
    on_sel(NULL, ld);
    gtk_widget_show_all(ld->dialog);
    gtk_dialog_run(GTK_DIALOG(ld->dialog));
    gtk_widget_destroy(ld->dialog);
    g_object_unref(ld->store);
    g_free(ld);
}
