/* feeddlg.c - diálogos de los canales RSS: agregar, renombrar, OPML
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "feeddlg.h"
#include "feed.h"
#include "sync.h"
#include "otternews.h"
#include "i18n.h"

static void
message(GtkWindow *parent, GtkMessageType type, const char *primary, const char *secondary)
{
    GtkWidget *d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, type, GTK_BUTTONS_CLOSE,
                                          "%s", primary);
    if (secondary)
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", secondary);
    gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
}

/* ====================================================================
 * Agregar
 * ==================================================================== */

typedef struct {
    GtkWidget *dlg, *entry, *find, *result, *ok, *spinner_lbl;
    char      *url, *title, *site;
    gboolean   alive, busy;
    int        refs;
} AddDlg;

static void
add_unref(AddDlg *a)
{
    if (--a->refs > 0)
        return;
    g_free(a->url);
    g_free(a->title);
    g_free(a->site);
    g_free(a);
}

static void
set_result(AddDlg *a, const char *markup)
{
    gtk_label_set_markup(GTK_LABEL(a->result), markup);
}

static void
on_probe_done(const SyncFeedTestResult *r, gpointer data)
{
    AddDlg *a = data;
    if (a->alive) {
        a->busy = FALSE;
        gtk_widget_set_sensitive(a->find, TRUE);
        gtk_widget_set_sensitive(a->entry, TRUE);
        if (r->ok) {
            char *n = g_strdup_printf(ngettext("%u entry now", "%u entries now", r->items),
                                      r->items);
            char *t = g_markup_printf_escaped(
                "<span foreground=\"#2E7D32\">✔</span> <b>%s</b>\n"
                "<small>%s · %s</small>",
                r->title && *r->title ? r->title : _("(untitled)"), r->url, n);
            g_free(n);
            set_result(a, t);
            g_free(t);
            g_free(a->url); g_free(a->title); g_free(a->site);
            a->url = g_strdup(r->url);
            a->title = g_strdup(r->title);
            a->site = g_strdup(r->site);
            gtk_widget_set_sensitive(a->ok, TRUE);
            gtk_widget_grab_default(a->ok);
            gtk_widget_grab_focus(a->ok);
        } else {
            char *t = g_markup_printf_escaped("<span foreground=\"" OTTER_RED "\">✘</span> %s",
                                              r->error);
            set_result(a, t);
            g_free(t);
        }
    }
    add_unref(a);
}

static void
on_find(GtkWidget *w, AddDlg *a)
{
    const char *u = gtk_entry_get_text(GTK_ENTRY(a->entry));
    while (g_ascii_isspace(*u))
        u++;
    if (!*u || a->busy)
        return;
    a->busy = TRUE;
    gtk_widget_set_sensitive(a->find, FALSE);
    gtk_widget_set_sensitive(a->entry, FALSE);
    gtk_widget_set_sensitive(a->ok, FALSE);
    set_result(a, _("<i>Looking for the feed…</i>"));
    a->refs++;
    sync_test_feed(u, on_probe_done, a);
}

static void
on_entry_changed(GtkWidget *w, AddDlg *a)
{
    gtk_widget_set_sensitive(a->ok, FALSE);
    set_result(a, "");
}

FeedConf *
feeddlg_add(GtkWindow *parent)
{
    AddDlg    *a = g_new0(AddDlg, 1);
    GtkWidget *box, *lbl, *row;
    FeedConf  *f = NULL;
    int        r;

    a->refs = 1;
    a->alive = TRUE;
    a->dlg = gtk_dialog_new_with_buttons(_("Add an RSS Feed"), parent,
                                         GTK_DIALOG_MODAL | GTK_DIALOG_NO_SEPARATOR,
                                         GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL, NULL);
    a->ok = gtk_dialog_add_button(GTK_DIALOG(a->dlg), GTK_STOCK_ADD, GTK_RESPONSE_ACCEPT);
    gtk_widget_set_sensitive(a->ok, FALSE);
    gtk_window_set_default_size(GTK_WINDOW(a->dlg), 480, -1);
    box = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(a->dlg)->vbox), box, TRUE, TRUE, 0);

    lbl = gtk_label_new(_("Enter the address of the feed (RSS or Atom), or "
                          "that of the site's page: if the page announces "
                          "a feed, OtterNews finds it."));
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);

    row = gtk_hbox_new(FALSE, 6);
    a->entry = gtk_entry_new();
    gtk_entry_set_activates_default(GTK_ENTRY(a->entry), FALSE);
    g_signal_connect(a->entry, "activate", G_CALLBACK(on_find), a);
    g_signal_connect(a->entry, "changed", G_CALLBACK(on_entry_changed), a);
    gtk_box_pack_start(GTK_BOX(row), a->entry, TRUE, TRUE, 0);
    a->find = gtk_button_new_with_mnemonic(_("_Find"));
    gtk_button_set_image(GTK_BUTTON(a->find),
                         gtk_image_new_from_stock(GTK_STOCK_FIND, GTK_ICON_SIZE_BUTTON));
    g_signal_connect(a->find, "clicked", G_CALLBACK(on_find), a);
    gtk_box_pack_start(GTK_BOX(row), a->find, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), row, FALSE, FALSE, 0);

    a->result = gtk_label_new(NULL);
    gtk_label_set_line_wrap(GTK_LABEL(a->result), TRUE);
    gtk_label_set_selectable(GTK_LABEL(a->result), TRUE);
    gtk_misc_set_alignment(GTK_MISC(a->result), 0, 0);
    gtk_widget_set_size_request(a->result, 440, 40);
    gtk_box_pack_start(GTK_BOX(box), a->result, FALSE, FALSE, 0);

    /* si hay una dirección en el portapapeles, se ofrece */
    {
        char *clip = gtk_clipboard_wait_for_text(gtk_clipboard_get(GDK_SELECTION_CLIPBOARD));
        if (clip) {
            g_strstrip(clip);
            if ((g_str_has_prefix(clip, "http://") || g_str_has_prefix(clip, "https://")) &&
                !strchr(clip, '\n') && strlen(clip) < 1024)
                gtk_entry_set_text(GTK_ENTRY(a->entry), clip);
            g_free(clip);
        }
    }
    gtk_widget_show_all(a->dlg);
    for (;;) {
        r = gtk_dialog_run(GTK_DIALOG(a->dlg));
        if (r != GTK_RESPONSE_ACCEPT || !a->url)
            break;
        if (feeds_find_url(a->url)) {
            char *t = g_markup_printf_escaped("<span foreground=\"" OTTER_RED "\">✘</span> %s",
                                              _("That feed is already in the list."));
            set_result(a, t);
            g_free(t);
            gtk_widget_set_sensitive(a->ok, FALSE);
            continue;
        }
        f = feeds_add(a->url, a->title, a->site);
        feeds_save(NULL);
        break;
    }
    a->alive = FALSE;
    gtk_widget_destroy(a->dlg);
    add_unref(a);
    return f;
}

/* ====================================================================
 * Renombrar y quitar
 * ==================================================================== */

gboolean
feeddlg_rename(GtkWindow *parent, FeedConf *f)
{
    GtkWidget *d, *box, *lbl, *entry;
    gboolean   ok = FALSE;

    d = gtk_dialog_new_with_buttons(_("Rename the Feed"), parent,
                                    GTK_DIALOG_MODAL | GTK_DIALOG_NO_SEPARATOR,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_OK, GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    box = gtk_vbox_new(FALSE, 6);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), box, TRUE, TRUE, 0);
    lbl = gtk_label_new(_("Name (empty = the one the feed gives):"));
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entry), f->title_auto ? "" : f->title);
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_entry_set_width_chars(GTK_ENTRY(entry), 40);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    gtk_widget_show_all(d);
    if (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        char *t = g_strstrip(g_strdup(gtk_entry_get_text(GTK_ENTRY(entry))));
        if (*t) {
            g_free(f->title);
            f->title = t;
            f->title_auto = FALSE;
        } else {
            /* el título vuelve con la próxima actualización */
            f->title_auto = TRUE;
            g_free(t);
        }
        feeds_save(NULL);
        ok = TRUE;
    }
    gtk_widget_destroy(d);
    return ok;
}

gboolean
feeddlg_confirm_remove(GtkWindow *parent, FeedConf *f)
{
    GtkWidget *d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                          GTK_BUTTONS_NONE, _("Remove the feed “%s”?"),
                                          f->title);
    int r;
    gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d),
        _("Its saved entries are deleted too.\n\n%s"), f->url);
    gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                           GTK_STOCK_REMOVE, GTK_RESPONSE_ACCEPT, NULL);
    r = gtk_dialog_run(GTK_DIALOG(d));
    gtk_widget_destroy(d);
    return r == GTK_RESPONSE_ACCEPT;
}

/* ====================================================================
 * OPML
 * ==================================================================== */

int
feeddlg_import_opml(GtkWindow *parent)
{
    GtkWidget     *fc;
    GtkFileFilter *flt;
    char          *path = NULL, *data = NULL;
    gsize          len;
    GError        *err = NULL;
    GPtrArray     *list;
    int            added = 0, dup = 0;
    guint          i;

    fc = gtk_file_chooser_dialog_new(_("Import Feeds (OPML)"), parent,
                                     GTK_FILE_CHOOSER_ACTION_OPEN,
                                     GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                     GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), g_get_home_dir());
    flt = gtk_file_filter_new();
    gtk_file_filter_set_name(flt, _("Feed lists (*.opml, *.xml)"));
    gtk_file_filter_add_pattern(flt, "*.opml");
    gtk_file_filter_add_pattern(flt, "*.OPML");
    gtk_file_filter_add_pattern(flt, "*.xml");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), flt);
    flt = gtk_file_filter_new();
    gtk_file_filter_set_name(flt, _("All files"));
    gtk_file_filter_add_pattern(flt, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), flt);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT)
        path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!path)
        return -1;
    if (!g_file_get_contents(path, &data, &len, &err) ||
        !(list = opml_parse(data, len, &err))) {
        message(parent, GTK_MESSAGE_ERROR, _("Could not read the feed list"),
                err ? err->message : NULL);
        g_clear_error(&err);
        g_free(data);
        g_free(path);
        return -1;
    }
    for (i = 0; i < list->len; i++) {
        OpmlEntry *e = list->pdata[i];
        if (feeds_find_url(e->url)) {
            dup++;
            continue;
        }
        feeds_add(e->url, e->title, e->site);
        added++;
    }
    feeds_save(NULL);
    {
        GString *t = g_string_new(NULL);
        g_string_printf(t, ngettext("%d new feed", "%d new feeds", added), added);
        if (dup)
            g_string_append_printf(t, ngettext("; %d was already in the list",
                                               "; %d were already in the list", dup), dup);
        message(parent, GTK_MESSAGE_INFO, _("Feeds imported"), t->str);
        g_string_free(t, TRUE);
    }
    g_ptr_array_free(list, TRUE);
    g_free(data);
    g_free(path);
    return added;
}

void
feeddlg_export_opml(GtkWindow *parent)
{
    GPtrArray *fa = feeds_get(), *list;
    GtkWidget *fc;
    char      *path = NULL, *xml;
    GError    *err = NULL;
    guint      i;

    if (!fa->len) {
        message(parent, GTK_MESSAGE_INFO, _("There are no feeds to export"), NULL);
        return;
    }
    fc = gtk_file_chooser_dialog_new(_("Export Feeds (OPML)"), parent,
                                     GTK_FILE_CHOOSER_ACTION_SAVE,
                                     GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                     GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), g_get_home_dir());
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), "otternews-canales.opml");
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT)
        path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!path)
        return;
    list = g_ptr_array_new_with_free_func((GDestroyNotify) opml_entry_free);
    for (i = 0; i < fa->len; i++) {
        FeedConf  *f = fa->pdata[i];
        OpmlEntry *e = g_new0(OpmlEntry, 1);
        e->title = g_strdup(f->title);
        e->url = g_strdup(f->url);
        e->site = g_strdup(f->site);
        g_ptr_array_add(list, e);
    }
    xml = opml_write(list, _("OtterNews feeds"));
    if (!g_file_set_contents(path, xml, -1, &err)) {
        message(parent, GTK_MESSAGE_ERROR, _("Could not export"), err->message);
        g_error_free(err);
    }
    g_free(xml);
    g_ptr_array_free(list, TRUE);
    g_free(path);
}
