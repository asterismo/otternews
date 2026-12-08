/* compose.c - escribir un tema nuevo o una respuesta
 *
 * Texto plano en UTF-8, sin HTML ni adjuntos. La respuesta lleva el
 * References completo (las referencias del mensaje más el mensaje) y va a
 * los grupos de su Followup-To, si lo tiene.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <gdk/gdkkeysyms.h>
#include "compose.h"
#include "mime.h"
#include "sync.h"
#include "prefs.h"
#include "icons.h"
#include "i18n.h"

typedef struct {
    Server          *s;
    GtkWidget       *win, *groups, *followup, *subject, *body, *wrap, *send, *status;
    char           **refs;
    char            *initial;     /* texto con el que arrancó: para saber si se tocó */
    guint            tag;
    ComposeSentFunc  sent;
    gpointer         data;
} Compose;

static char *
body_text(Compose *c)
{
    GtkTextBuffer *b = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->body));
    GtkTextIter    s, e;
    gtk_text_buffer_get_bounds(b, &s, &e);
    return gtk_text_buffer_get_text(b, &s, &e, FALSE);
}

static void
error_box(Compose *c, const char *primary, const char *secondary)
{
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(c->win), GTK_DIALOG_MODAL,
                                          GTK_MESSAGE_ERROR, GTK_BUTTONS_CLOSE, "%s", primary);
    if (secondary)
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", secondary);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

static gboolean
confirm(Compose *c, const char *primary, const char *secondary, const char *yes)
{
    GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(c->win), GTK_DIALOG_MODAL,
                                          GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE, "%s", primary);
    int        r;
    if (secondary)
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", secondary);
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           yes, GTK_RESPONSE_ACCEPT, NULL);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_ACCEPT;
}

/* ¿Escribió algo además de la cita? */
static gboolean
has_own_text(const char *body)
{
    char   **l = g_strsplit(body, "\n", -1);
    gboolean own = FALSE;
    int      i;
    for (i = 0; l[i] && !own; i++) {
        char *t = g_strstrip(g_strdup(l[i]));
        if (*t && t[0] != '>' && !mime_is_attribution(t))
            own = TRUE;
        g_free(t);
    }
    g_strfreev(l);
    return own;
}

static void
set_busy(Compose *c, gboolean busy, const char *msg)
{
    gtk_widget_set_sensitive(c->send, !busy);
    gtk_widget_set_sensitive(c->body, !busy);
    gtk_widget_set_sensitive(c->groups, !busy);
    gtk_widget_set_sensitive(c->subject, !busy);
    gtk_widget_set_sensitive(c->followup, !busy);
    gtk_label_set_text(GTK_LABEL(c->status), msg ? msg : "");
}

static void
on_send(GtkWidget *w, Compose *c)
{
    char    *groups = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(c->groups))));
    char    *subject = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(c->subject))));
    char    *fu = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(c->followup))));
    char    *body = body_text(c), *raw;
    Identity id;

    if (!c->s->email || !strchr(c->s->email, '@')) {
        error_box(c, _("Your email address is missing"),
                  _("Usenet requires a sender with an email address. Fill "
                    "it in at Edit → Servers → Edit → Identity."));
        goto out;
    }
    if (!*groups) {
        error_box(c, _("The group is missing"), _("Enter at least one group in “Groups”."));
        gtk_widget_grab_focus(c->groups);
        goto out;
    }
    if (!*subject) {
        error_box(c, _("The subject is missing"), NULL);
        gtk_widget_grab_focus(c->subject);
        goto out;
    }
    if (!has_own_text(body)) {
        error_box(c, _("The message is empty"),
                  c->refs ? _("The reply only has the quote: write something of your own.") : NULL);
        gtk_widget_grab_focus(c->body);
        goto out;
    }
    if (strchr(groups, ',') && !*fu &&
        !confirm(c, _("Post to several groups at once?"),
                 _("The replies will go to all of them. To gather them in "
                   "one, put that group in “Follow-up” (Followup-To)."), _("_Post Anyway")))
        goto out;
    if (!sync_running(c->s->id)) {
        error_box(c, _("The server is not connected"), _("Try again in a moment."));
        goto out;
    }

    if (prefs.wrap_compose) {
        char *wrapped = mime_wrap_text(body, 72);
        g_free(body);
        body = wrapped;
    }
    id.name = c->s->fullname;
    id.email = c->s->email;
    id.organization = c->s->organization;
    id.signature = c->s->signature;
    raw = mime_build_post(&id, groups, fu, subject, body, c->refs);
    set_busy(c, TRUE, _("Posting…"));
    c->tag = sync_post(c->s->id, raw);
    g_free(raw);
out:
    g_free(groups);
    g_free(subject);
    g_free(fu);
    g_free(body);
}

static void
on_sync_event(const SyncEvent *ev, gpointer data)
{
    Compose *c = data;
    if (ev->type != SYNC_EV_POSTED || !c->tag || ev->tag != c->tag)
        return;
    c->tag = 0;
    if (ev->ok) {
        char *groups = g_strdup(gtk_entry_get_text(GTK_ENTRY(c->groups)));
        if (c->sent)
            c->sent(c->s->id, groups, c->data);
        g_free(groups);
        gtk_widget_destroy(c->win);
    } else {
        set_busy(c, FALSE, NULL);
        error_box(c, _("The server did not accept the message"), ev->text);
    }
}

static gboolean
on_delete(GtkWidget *w, GdkEvent *ev, Compose *c)
{
    char    *body = body_text(c);
    gboolean touched = g_strcmp0(body, c->initial) != 0;
    g_free(body);
    if (c->tag)
        return !confirm(c, _("Still posting"), _("If you close "
                                                           "now you will "
                                                           "not know "
                                                           "whether the "
                                                           "server "
                                                           "accepted it."), _("_Close Anyway"));
    if (touched)
        return !confirm(c, _("Discard the message?"), NULL, _("_Discard"));
    return FALSE;
}

static void
on_cancel(GtkWidget *w, Compose *c)
{
    if (!on_delete(c->win, NULL, c))
        gtk_widget_destroy(c->win);
}

static void
on_wrap(GtkToggleButton *b, Compose *c)
{
    prefs.wrap_compose = gtk_toggle_button_get_active(b);
    prefs_save();
}

static void
on_destroy(GtkWidget *w, Compose *c)
{
    sync_remove_listener(on_sync_event, c);
    server_free(c->s);
    g_strfreev(c->refs);
    g_free(c->initial);
    g_free(c);
}

static GtkWidget *
field(GtkWidget *table, int r, const char *label, GtkWidget *w)
{
    GtkWidget *l = gtk_label_new_with_mnemonic(label);
    gtk_misc_set_alignment(GTK_MISC(l), 1, 0.5);
    gtk_label_set_mnemonic_widget(GTK_LABEL(l), w);
    gtk_table_attach(GTK_TABLE(table), l, 0, 1, r, r + 1, GTK_FILL, GTK_FILL, 0, 0);
    gtk_table_attach(GTK_TABLE(table), w, 1, 2, r, r + 1, GTK_EXPAND | GTK_FILL, 0, 0, 0);
    return w;
}

void
compose_open(GtkWindow *parent, const Server *s, const ComposeInit *init,
             ComposeSentFunc sent, gpointer data)
{
    Compose       *c = g_new0(Compose, 1);
    GtkWidget     *vb, *t, *sw, *hb, *b, *l;
    GtkTextBuffer *buf;
    GtkTextIter    it;
    GtkAccelGroup *accel = gtk_accel_group_new();
    char          *from, *title;

    c->s = server_copy(s);
    c->refs = init->refs ? g_strdupv(init->refs) : NULL;
    c->sent = sent;
    c->data = data;

    c->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    title = g_strdup_printf(_("%s — OtterNews"), init->subject ? init->subject : _("New Topic"));
    gtk_window_set_title(GTK_WINDOW(c->win), title);
    g_free(title);
    gtk_window_set_transient_for(GTK_WINDOW(c->win), parent);
    gtk_window_set_default_size(GTK_WINDOW(c->win), 680, 560);
    gtk_window_add_accel_group(GTK_WINDOW(c->win), accel);
    g_object_unref(accel);

    vb = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(vb), 8);
    gtk_container_add(GTK_CONTAINER(c->win), vb);

    if (init->note) {
        GtkWidget *ev = gtk_event_box_new(), *nl = gtk_label_new(init->note);
        GdkColor   bg;
        gdk_color_parse("#FFF3CD", &bg);
        gtk_widget_modify_bg(ev, GTK_STATE_NORMAL, &bg);
        gtk_label_set_line_wrap(GTK_LABEL(nl), TRUE);
        gtk_misc_set_alignment(GTK_MISC(nl), 0, 0.5);
        gtk_misc_set_padding(GTK_MISC(nl), 8, 6);
        gtk_container_add(GTK_CONTAINER(ev), nl);
        gtk_box_pack_start(GTK_BOX(vb), ev, FALSE, FALSE, 0);
    }

    t = gtk_table_new(4, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(t), 4);
    gtk_table_set_col_spacings(GTK_TABLE(t), 8);
    {
        const char *name = s->fullname && *s->fullname ? s->fullname : NULL;
        const char *mail = s->email && *s->email ? s->email : _("(email missing)");
        from = name ? g_strdup_printf("%s <%s>  ·  %s", name, mail, server_label(s))
                    : g_strdup_printf("%s  ·  %s", mail, server_label(s));
        l = gtk_label_new(from);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        g_free(from);
        field(t, 0, "De:", l);
    }
    c->groups = field(t, 1, _("_Groups:"), gtk_entry_new());
    gtk_entry_set_text(GTK_ENTRY(c->groups), init->newsgroups ? init->newsgroups : "");
    gtk_widget_set_tooltip_text(c->groups, _("Separated by commas. Better just one."));
    c->followup = field(t, 2, _("_Follow-up:"), gtk_entry_new());
    gtk_entry_set_text(GTK_ENTRY(c->followup), init->followup_to ? init->followup_to : "");
    gtk_widget_set_tooltip_text(c->followup, _("Followup-To: which group "
                                               "the replies go to. Empty: "
                                               "the same groups."));
    c->subject = field(t, 3, _("_Subject:"), gtk_entry_new());
    gtk_entry_set_text(GTK_ENTRY(c->subject), init->subject ? init->subject : "");
    gtk_box_pack_start(GTK_BOX(vb), t, FALSE, FALSE, 0);

    c->body = gtk_text_view_new();
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(c->body), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(c->body), 4);
    {
        PangoFontDescription *f = pango_font_description_from_string("Monospace");
        gtk_widget_modify_font(c->body, f);
        pango_font_description_free(f);
    }
    buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(c->body));
    gtk_text_buffer_set_text(buf, init->quote ? init->quote : "", -1);
    gtk_text_buffer_get_end_iter(buf, &it);
    gtk_text_buffer_place_cursor(buf, &it);   /* se escribe abajo de la cita */
    c->initial = body_text(c);
    sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(sw), c->body);
    gtk_box_pack_start(GTK_BOX(vb), sw, TRUE, TRUE, 0);

    if (s->signature && *s->signature) {
        char *sig = g_markup_printf_escaped(_("<span size=\"small\" "
                                              "foreground=\"#8D99AE\">The "
                                              "signature is added:\n-- "
                                              "\n%s</span>"), s->signature);
        l = gtk_label_new(NULL);
        gtk_label_set_markup(GTK_LABEL(l), sig);
        gtk_misc_set_alignment(GTK_MISC(l), 0, 0.5);
        g_free(sig);
        gtk_box_pack_start(GTK_BOX(vb), l, FALSE, FALSE, 0);
    }

    hb = gtk_hbox_new(FALSE, 8);
    c->wrap = gtk_check_button_new_with_mnemonic(_("_Wrap lines at 72 columns"));
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(c->wrap), prefs.wrap_compose);
    gtk_widget_set_tooltip_text(c->wrap, _("When posting, breaks long "
                                           "paragraphs. Quotes and the "
                                           "signature are not touched."));
    g_signal_connect(c->wrap, "toggled", G_CALLBACK(on_wrap), c);
    gtk_box_pack_start(GTK_BOX(hb), c->wrap, FALSE, FALSE, 0);
    c->status = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(c->status), 1, 0.5);
    gtk_box_pack_start(GTK_BOX(hb), c->status, TRUE, TRUE, 0);
    b = gtk_button_new_from_stock(GTK_STOCK_CANCEL);
    g_signal_connect(b, "clicked", G_CALLBACK(on_cancel), c);
    gtk_box_pack_start(GTK_BOX(hb), b, FALSE, FALSE, 0);
    c->send = gtk_button_new_with_mnemonic(_("_Post"));
    gtk_button_set_image(GTK_BUTTON(c->send),
                         gtk_image_new_from_stock(init->refs ? OTTER_STOCK_REPLY
                                                             : OTTER_STOCK_NEW_TOPIC,
                                                  GTK_ICON_SIZE_BUTTON));
    gtk_widget_set_tooltip_text(c->send, _("Post to the group (Ctrl+Enter)"));
    gtk_widget_add_accelerator(c->send, "clicked", accel, GDK_KEY_Return, GDK_CONTROL_MASK,
                               GTK_ACCEL_VISIBLE);
    g_signal_connect(c->send, "clicked", G_CALLBACK(on_send), c);
    gtk_box_pack_start(GTK_BOX(hb), c->send, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(vb), hb, FALSE, FALSE, 0);

    g_signal_connect(c->win, "delete-event", G_CALLBACK(on_delete), c);
    g_signal_connect(c->win, "destroy", G_CALLBACK(on_destroy), c);
    sync_add_listener(on_sync_event, c);
    gtk_widget_show_all(c->win);
    gtk_widget_grab_focus(init->subject ? c->body : c->subject);
}
