/* migrate.c - llevar todo OtterNews a otra PC
 *
 * El trabajo pesado lo hacen tar y gpg, unidos por una tubería: el
 * archivo sin cifrar nunca toca el disco. La contraseña le llega a gpg
 * por el descriptor 3 (--passphrase-fd), no por la línea de comandos.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include <glib-unix.h>
#include <gio/gio.h>
#include "migrate.h"
#include "server.h"
#include "otternews.h"
#include "i18n.h"

#define MIGRATE_ERROR (g_quark_from_static_string("otternews-migrar"))
enum { MIGRATE_ERR_NO_GPG = 1, MIGRATE_ERR_PASSPHRASE, MIGRATE_ERR_FAILED,
       MIGRATE_ERR_NOT_OURS, MIGRATE_ERR_CANCELLED };

#define INFO_NAME "otternews-todo.txt"

static char        **saved_argv;
static GCancellable *running;       /* la exportación o importación en curso */

void
migrate_set_argv(char **argv)
{
    saved_argv = g_strdupv(argv);
}

/* ====================================================================
 * gpg
 * ==================================================================== */

/* gpg2 o gpg, y si es 2.x (que necesita --pinentry-mode loopback) */
static char *
find_gpg(gboolean *v2, gboolean *nocache, GError **err)
{
    static const char *const names[] = { "gpg2", "gpg", NULL };
    int i;
    for (i = 0; names[i]; i++) {
        char *p = g_find_program_in_path(names[i]), *out = NULL;
        char *argv[] = { p, "--version", NULL };
        int   maj = 0, min = 0, mic = 0;
        if (!p)
            continue;
        if (g_spawn_sync(NULL, argv, NULL, G_SPAWN_STDERR_TO_DEV_NULL, NULL, NULL, &out,
                         NULL, NULL, NULL) && out) {
            const char *v = strstr(out, ") ");
            if (v)
                sscanf(v + 2, "%d.%d.%d", &maj, &min, &mic);
        }
        g_free(out);
        if (maj >= 1) {
            *v2 = maj >= 2;
            /* --no-symkey-cache: desde 2.2.7 */
            *nocache = maj > 2 || (maj == 2 && (min > 2 || (min == 2 && mic >= 7)));
            return p;
        }
        g_free(p);
    }
    g_set_error(err, MIGRATE_ERROR, MIGRATE_ERR_NO_GPG,
                _("GnuPG (gpg) is needed to encrypt and decrypt. In Slackware it is the "
                  "gnupg2 package."));
    return NULL;
}

static void
gpg_common(GPtrArray *a, gboolean v2, gboolean nocache)
{
    g_ptr_array_add(a, g_strdup("--batch"));
    g_ptr_array_add(a, g_strdup("--yes"));
    g_ptr_array_add(a, g_strdup("--no-tty"));
    g_ptr_array_add(a, g_strdup("--quiet"));
    if (v2) {
        g_ptr_array_add(a, g_strdup("--pinentry-mode"));
        g_ptr_array_add(a, g_strdup("loopback"));
    }
    if (nocache)
        g_ptr_array_add(a, g_strdup("--no-symkey-cache"));
    g_ptr_array_add(a, g_strdup("--passphrase-fd"));
    g_ptr_array_add(a, g_strdup("3"));
}

/* ====================================================================
 * Dos procesos unidos por una tubería, sin trabar la interfaz
 * ==================================================================== */

typedef struct {
    GSubprocess *proc[2];
    char        *errtext[2];
    int          status[2];
    gboolean     exited[2];
    int          pending;
} Pipeline;

static void
on_done(GObject *src, GAsyncResult *res, gpointer data)
{
    Pipeline *p = data;
    int       i = G_SUBPROCESS(src) == p->proc[0] ? 0 : 1;
    char     *err = NULL;
    g_subprocess_communicate_utf8_finish(G_SUBPROCESS(src), res, NULL, &err, NULL);
    p->errtext[i] = err;
    p->exited[i] = g_subprocess_get_if_exited(G_SUBPROCESS(src));
    p->status[i] = p->exited[i] ? g_subprocess_get_exit_status(G_SUBPROCESS(src)) : -1;
    p->pending--;
}

static void
on_cancel(GCancellable *c, Pipeline *p)
{
    int i;
    for (i = 0; i < 2; i++)
        if (p->proc[i])
            g_subprocess_force_exit(p->proc[i]);
}

/* argv1 | argv2. passfd_of: cuál de los dos lleva la contraseña por el fd 3
 * (-1 ninguno). Espera haciendo andar el bucle principal. */
static gboolean
run_pipeline(char **argv1, char **argv2, int passfd_of, const char *passphrase,
             Pipeline *p, GError **err)
{
    GSubprocessLauncher *l[2];
    int                  pipefd[2], pass[2] = { -1, -1 }, i;
    gulong               cid = 0;

    memset(p, 0, sizeof *p);
    if (!g_unix_open_pipe(pipefd, FD_CLOEXEC, err))
        return FALSE;
    if (passfd_of >= 0) {
        gsize len = strlen(passphrase);
        if (!g_unix_open_pipe(pass, FD_CLOEXEC, err)) {
            close(pipefd[0]);
            close(pipefd[1]);
            return FALSE;
        }
        /* entra entera en la tubería: no hace falta otro hilo */
        if (write(pass[1], passphrase, len) != (gssize) len || write(pass[1], "\n", 1) != 1)
            g_warning("passphrase pipe: %s", g_strerror(errno));
        close(pass[1]);
    }
    for (i = 0; i < 2; i++) {
        l[i] = g_subprocess_launcher_new(G_SUBPROCESS_FLAGS_STDERR_PIPE);
        g_subprocess_launcher_setenv(l[i], "LC_ALL", "C", TRUE);  /* mensajes previsibles */
    }
    g_subprocess_launcher_take_stdout_fd(l[0], pipefd[1]);
    g_subprocess_launcher_take_stdin_fd(l[1], pipefd[0]);
    if (passfd_of >= 0)
        g_subprocess_launcher_take_fd(l[passfd_of], pass[0], 3);

    p->proc[0] = g_subprocess_launcher_spawnv(l[0], (const char *const *) argv1, err);
    p->proc[1] = p->proc[0] ? g_subprocess_launcher_spawnv(l[1], (const char *const *) argv2,
                                                           err) : NULL;
    /* así se cierran nuestras copias de la tubería y el otro ve el final */
    g_object_unref(l[0]);
    g_object_unref(l[1]);
    if (!p->proc[1]) {
        if (p->proc[0]) {
            g_subprocess_force_exit(p->proc[0]);
            g_subprocess_wait(p->proc[0], NULL, NULL);
            g_object_unref(p->proc[0]);
        }
        p->proc[0] = NULL;
        return FALSE;
    }
    p->pending = 2;
    for (i = 0; i < 2; i++)
        g_subprocess_communicate_utf8_async(p->proc[i], NULL, NULL, on_done, p);
    if (running)
        cid = g_cancellable_connect(running, G_CALLBACK(on_cancel), p, NULL);
    while (p->pending > 0)
        g_main_context_iteration(NULL, TRUE);
    if (cid)
        g_cancellable_disconnect(running, cid);
    return TRUE;
}

static void
pipeline_clear(Pipeline *p)
{
    int i;
    for (i = 0; i < 2; i++) {
        if (p->proc[i])
            g_object_unref(p->proc[i]);
        g_free(p->errtext[i]);
    }
    memset(p, 0, sizeof *p);
}

static const char *
first_line(const char *s, char *buf, gsize n)
{
    const char *e;
    if (!s)
        return "";
    while (*s == '\n')
        s++;
    e = strchr(s, '\n');
    g_strlcpy(buf, s, MIN(n, e ? (gsize) (e - s) + 1 : n));
    return buf;
}

/* ====================================================================
 * Exportar
 * ==================================================================== */

gboolean
migrate_export_to(const char *dest, const char *passphrase, gboolean with_cache,
                  GError **err)
{
    gboolean   v2, nocache, ok = FALSE;
    char      *gpg = find_gpg(&v2, &nocache, err);
    char      *tmp = NULL, *cfg = otter_config_dir(), *data = otter_data_dir();
    char      *partial = g_strconcat(dest, ".parcial", NULL);
    char      *l, *info, *host;
    GPtrArray *t, *g;
    Pipeline   p;
    GDateTime *now;
    char       buf[512];

    if (!gpg)
        goto out;
    /* una carpeta con enlaces «config» y «cache» y la ficha: así adentro del
     * archivo los nombres no dependen de dónde estén en esta PC */
    tmp = g_dir_make_tmp("otternews-exportar-XXXXXX", err);
    if (!tmp)
        goto out;
    l = g_build_filename(tmp, "config", NULL);
    if (symlink(cfg, l) < 0) {
        g_set_error(err, G_FILE_ERROR, g_file_error_from_errno(errno), "%s", g_strerror(errno));
        g_free(l);
        goto out;
    }
    g_free(l);
    if (with_cache && g_file_test(data, G_FILE_TEST_IS_DIR)) {
        l = g_build_filename(tmp, "cache", NULL);
        if (symlink(data, l) < 0)
            with_cache = FALSE;
        g_free(l);
    } else {
        with_cache = FALSE;
    }
    now = g_date_time_new_now_local();
    host = g_strdup(g_get_host_name());
    info = g_strdup_printf("# OtterNews: todo, para otra PC\n[otternews]\nversion=%s\n"
                           "fecha=%s\nequipo=%s\ncache=%s\n", OTTER_VERSION,
                           g_date_time_format(now, "%Y-%m-%d %H:%M"), host,
                           with_cache ? "true" : "false");
    g_date_time_unref(now);
    g_free(host);
    l = g_build_filename(tmp, INFO_NAME, NULL);
    ok = g_file_set_contents(l, info, -1, err);
    g_free(l);
    g_free(info);
    if (!ok)
        goto out;
    ok = FALSE;

    t = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(t, g_strdup("tar"));
    g_ptr_array_add(t, g_strdup("-C"));
    g_ptr_array_add(t, g_strdup(tmp));
    g_ptr_array_add(t, g_strdup("-h"));                 /* seguir «config» y «cache» */
    g_ptr_array_add(t, g_strdup("--exclude=*.parcial"));
    g_ptr_array_add(t, g_strdup("-czf"));
    g_ptr_array_add(t, g_strdup("-"));
    g_ptr_array_add(t, g_strdup(INFO_NAME));
    g_ptr_array_add(t, g_strdup("config"));
    if (with_cache)
        g_ptr_array_add(t, g_strdup("cache"));
    g_ptr_array_add(t, NULL);

    g = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(g, g_strdup(gpg));
    gpg_common(g, v2, nocache);
    g_ptr_array_add(g, g_strdup("--symmetric"));
    g_ptr_array_add(g, g_strdup("--cipher-algo"));
    g_ptr_array_add(g, g_strdup("AES256"));
    g_ptr_array_add(g, g_strdup("--s2k-mode"));
    g_ptr_array_add(g, g_strdup("3"));
    g_ptr_array_add(g, g_strdup("--s2k-digest-algo"));
    g_ptr_array_add(g, g_strdup("SHA512"));
    g_ptr_array_add(g, g_strdup("--s2k-count"));
    g_ptr_array_add(g, g_strdup("65011712"));
    g_ptr_array_add(g, g_strdup("--compress-algo"));     /* ya va comprimido */
    g_ptr_array_add(g, g_strdup("none"));
    g_ptr_array_add(g, g_strdup("-o"));
    g_ptr_array_add(g, g_strdup(partial));
    g_ptr_array_add(g, NULL);

    if (run_pipeline((char **) t->pdata, (char **) g->pdata, 1, passphrase, &p, err)) {
        /* tar sale con 1 si algo cambió mientras leía (la caché está viva) */
        gboolean tar_ok = p.exited[0] && (p.status[0] == 0 || p.status[0] == 1);
        gboolean gpg_ok = p.exited[1] && p.status[1] == 0;
        if (running && g_cancellable_is_cancelled(running))
            g_set_error(err, MIGRATE_ERROR, MIGRATE_ERR_CANCELLED, _("Cancelled"));
        else if (!tar_ok)
            g_set_error(err, MIGRATE_ERROR, MIGRATE_ERR_FAILED, _("tar failed: %s"),
                        first_line(p.errtext[0], buf, sizeof buf));
        else if (!gpg_ok)
            g_set_error(err, MIGRATE_ERROR, MIGRATE_ERR_FAILED, _("gpg failed: %s"),
                        first_line(p.errtext[1], buf, sizeof buf));
        else if (g_rename(partial, dest) < 0)
            g_set_error(err, G_FILE_ERROR, g_file_error_from_errno(errno), "%s: %s", dest,
                        g_strerror(errno));
        else
            ok = TRUE;
        pipeline_clear(&p);
    }
    g_ptr_array_free(t, TRUE);
    g_ptr_array_free(g, TRUE);

out:
    if (!ok)
        g_unlink(partial);
    else
        g_chmod(dest, 0600);
    if (tmp) {
        char *a = g_build_filename(tmp, "config", NULL), *b = g_build_filename(tmp, "cache", NULL),
             *c = g_build_filename(tmp, INFO_NAME, NULL);
        g_unlink(a); g_unlink(b); g_unlink(c);
        g_rmdir(tmp);
        g_free(a); g_free(b); g_free(c);
    }
    g_free(partial);
    g_free(tmp);
    g_free(cfg);
    g_free(data);
    g_free(gpg);
    return ok;
}

/* ====================================================================
 * Importar
 * ==================================================================== */

gboolean
migrate_unpack(const char *file, const char *passphrase, const char *staging, GError **err)
{
    gboolean   v2, nocache, ok = FALSE;
    char      *gpg = find_gpg(&v2, &nocache, err), *info, buf[512];
    GPtrArray *g, *t;
    Pipeline   p;

    if (!gpg)
        return FALSE;
    g = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(g, g_strdup(gpg));
    gpg_common(g, v2, nocache);
    g_ptr_array_add(g, g_strdup("--decrypt"));
    g_ptr_array_add(g, g_strdup(file));
    g_ptr_array_add(g, NULL);

    t = g_ptr_array_new_with_free_func(g_free);
    g_ptr_array_add(t, g_strdup("tar"));
    g_ptr_array_add(t, g_strdup("-C"));
    g_ptr_array_add(t, g_strdup(staging));
    g_ptr_array_add(t, g_strdup("--no-same-owner"));
    g_ptr_array_add(t, g_strdup("-xzf"));
    g_ptr_array_add(t, g_strdup("-"));
    /* todo queda adentro de la carpeta de trabajo: GNU tar quita la «/» del
     * principio y no saca nada con «..»; después se usan solo config y cache */
    g_ptr_array_add(t, NULL);

    if (run_pipeline((char **) g->pdata, (char **) t->pdata, 0, passphrase, &p, err)) {
        gboolean gpg_ok = p.exited[0] && p.status[0] == 0;
        if (running && g_cancellable_is_cancelled(running))
            g_set_error(err, MIGRATE_ERROR, MIGRATE_ERR_CANCELLED, _("Cancelled"));
        else if (!gpg_ok && p.errtext[0] &&
                 (strstr(p.errtext[0], "Bad session key") ||
                  strstr(p.errtext[0], "bad passphrase") ||
                  strstr(p.errtext[0], "decryption failed")))
            g_set_error(err, MIGRATE_ERROR, MIGRATE_ERR_PASSPHRASE,
                        _("The password is not right."));
        else if (!gpg_ok)
            g_set_error(err, MIGRATE_ERROR, MIGRATE_ERR_NOT_OURS,
                        _("Could not decrypt the file: %s"),
                        first_line(p.errtext[0], buf, sizeof buf));
        else if (!p.exited[1] || p.status[1] != 0)
            g_set_error(err, MIGRATE_ERROR, MIGRATE_ERR_NOT_OURS,
                        _("This is not an OtterNews export: %s"),
                        first_line(p.errtext[1], buf, sizeof buf));
        else
            ok = TRUE;
        pipeline_clear(&p);
    }
    g_ptr_array_free(g, TRUE);
    g_ptr_array_free(t, TRUE);
    g_free(gpg);
    if (!ok)
        return FALSE;
    info = g_build_filename(staging, INFO_NAME, NULL);
    if (!g_file_test(info, G_FILE_TEST_EXISTS)) {
        g_set_error(err, MIGRATE_ERROR, MIGRATE_ERR_NOT_OURS,
                    _("This is not an OtterNews export."));
        ok = FALSE;
    }
    g_free(info);
    return ok;
}

/* ====================================================================
 * Las ventanas
 * ==================================================================== */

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

static guint64
dir_size(const char *path)
{
    GFile  *f = g_file_new_for_path(path);
    guint64 n = 0;
    g_file_measure_disk_usage(f, G_FILE_MEASURE_APPARENT_SIZE, NULL, NULL, NULL, &n, NULL,
                              NULL, NULL);
    g_object_unref(f);
    return n;
}

/* Una ventanita con la barra que va y viene, el avance y «Cancelar» */
typedef struct {
    GtkWidget *win, *bar, *lbl;
    char      *watch;     /* el archivo que se va escribiendo, para mostrar el tamaño */
    guint      timer;
} Progress;

static gboolean
progress_tick(gpointer data)
{
    Progress *pr = data;
    GStatBuf  st;
    gtk_progress_bar_pulse(GTK_PROGRESS_BAR(pr->bar));
    if (pr->watch && g_stat(pr->watch, &st) == 0) {
        char *sz = g_format_size(st.st_size);
        char *t = g_strdup_printf(_("%s written"), sz);
        gtk_label_set_text(GTK_LABEL(pr->lbl), t);
        g_free(t);
        g_free(sz);
    }
    return TRUE;
}

static void
on_progress_cancel(GtkWidget *w, gpointer unused)
{
    if (running)
        g_cancellable_cancel(running);
}

static Progress *
progress_new(GtkWindow *parent, const char *title, const char *watch)
{
    Progress  *pr = g_new0(Progress, 1);
    GtkWidget *box, *b, *bb;

    pr->win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(pr->win), title);
    gtk_window_set_transient_for(GTK_WINDOW(pr->win), parent);
    gtk_window_set_modal(GTK_WINDOW(pr->win), TRUE);
    gtk_window_set_deletable(GTK_WINDOW(pr->win), FALSE);
    gtk_window_set_resizable(GTK_WINDOW(pr->win), FALSE);
    gtk_window_set_position(GTK_WINDOW(pr->win), GTK_WIN_POS_CENTER_ON_PARENT);
    box = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);
    gtk_container_add(GTK_CONTAINER(pr->win), box);
    b = gtk_label_new(title);
    gtk_misc_set_alignment(GTK_MISC(b), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), b, FALSE, FALSE, 0);
    pr->bar = gtk_progress_bar_new();
    gtk_widget_set_size_request(pr->bar, 340, -1);
    gtk_box_pack_start(GTK_BOX(box), pr->bar, FALSE, FALSE, 0);
    pr->lbl = gtk_label_new("");
    gtk_misc_set_alignment(GTK_MISC(pr->lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), pr->lbl, FALSE, FALSE, 0);
    bb = gtk_hbutton_box_new();
    gtk_button_box_set_layout(GTK_BUTTON_BOX(bb), GTK_BUTTONBOX_END);
    b = gtk_button_new_from_stock(GTK_STOCK_CANCEL);
    g_signal_connect(b, "clicked", G_CALLBACK(on_progress_cancel), NULL);
    gtk_container_add(GTK_CONTAINER(bb), b);
    gtk_box_pack_start(GTK_BOX(box), bb, FALSE, FALSE, 0);
    pr->watch = g_strdup(watch);
    gtk_widget_show_all(pr->win);
    pr->timer = g_timeout_add(120, progress_tick, pr);
    return pr;
}

static void
progress_free(Progress *pr)
{
    g_source_remove(pr->timer);
    gtk_widget_destroy(pr->win);
    g_free(pr->watch);
    g_free(pr);
}

/* La contraseña: dos veces al exportar, una al importar */
static char *
ask_passphrase(GtkWindow *parent, gboolean twice, const char *intro, gboolean *with_cache)
{
    GtkWidget *d, *box, *lbl, *tbl, *e1, *e2 = NULL, *ck = NULL, *warn;
    char      *res = NULL;

    d = gtk_dialog_new_with_buttons(twice ? _("Export Everything") : _("Import Everything"),
                                    parent, GTK_DIALOG_MODAL | GTK_DIALOG_NO_SEPARATOR,
                                    GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                    GTK_STOCK_OK, GTK_RESPONSE_ACCEPT, NULL);
    gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
    box = gtk_vbox_new(FALSE, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);
    gtk_box_pack_start(GTK_BOX(GTK_DIALOG(d)->vbox), box, TRUE, TRUE, 0);
    lbl = gtk_label_new(intro);
    gtk_label_set_line_wrap(GTK_LABEL(lbl), TRUE);
    gtk_widget_set_size_request(lbl, 420, -1);
    gtk_misc_set_alignment(GTK_MISC(lbl), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);

    tbl = gtk_table_new(2, 2, FALSE);
    gtk_table_set_row_spacings(GTK_TABLE(tbl), 6);
    gtk_table_set_col_spacings(GTK_TABLE(tbl), 8);
    lbl = gtk_label_new_with_mnemonic(_("_Password:"));
    gtk_misc_set_alignment(GTK_MISC(lbl), 1, 0.5);
    gtk_table_attach(GTK_TABLE(tbl), lbl, 0, 1, 0, 1, GTK_FILL, 0, 0, 0);
    e1 = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(e1), FALSE);
    gtk_entry_set_activates_default(GTK_ENTRY(e1), TRUE);
    gtk_label_set_mnemonic_widget(GTK_LABEL(lbl), e1);
    gtk_table_attach_defaults(GTK_TABLE(tbl), e1, 1, 2, 0, 1);
    if (twice) {
        lbl = gtk_label_new_with_mnemonic(_("_Repeat it:"));
        gtk_misc_set_alignment(GTK_MISC(lbl), 1, 0.5);
        gtk_table_attach(GTK_TABLE(tbl), lbl, 0, 1, 1, 2, GTK_FILL, 0, 0, 0);
        e2 = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(e2), FALSE);
        gtk_entry_set_activates_default(GTK_ENTRY(e2), TRUE);
        gtk_label_set_mnemonic_widget(GTK_LABEL(lbl), e2);
        gtk_table_attach_defaults(GTK_TABLE(tbl), e2, 1, 2, 1, 2);
    }
    gtk_box_pack_start(GTK_BOX(box), tbl, FALSE, FALSE, 0);
    if (with_cache) {
        ck = gtk_check_button_new_with_mnemonic(_("Include the _cache (messages and entries "
                                                  "already downloaded)"));
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(ck), *with_cache);
        gtk_box_pack_start(GTK_BOX(box), ck, FALSE, FALSE, 0);
    }
    warn = gtk_label_new(NULL);
    gtk_misc_set_alignment(GTK_MISC(warn), 0, 0.5);
    gtk_box_pack_start(GTK_BOX(box), warn, FALSE, FALSE, 0);
    gtk_widget_show_all(d);

    while (gtk_dialog_run(GTK_DIALOG(d)) == GTK_RESPONSE_ACCEPT) {
        const char *a = gtk_entry_get_text(GTK_ENTRY(e1));
        const char *msg = NULL;
        if (!*a)
            msg = _("Write a password.");
        else if (twice && strcmp(a, gtk_entry_get_text(GTK_ENTRY(e2))))
            msg = _("The two passwords are not the same.");
        else if (twice && g_utf8_strlen(a, -1) < 8)
            msg = _("Use at least 8 characters: the file carries your passwords.");
        if (msg) {
            char *m = g_markup_printf_escaped("<span foreground=\"" OTTER_RED "\">%s</span>", msg);
            gtk_label_set_markup(GTK_LABEL(warn), m);
            g_free(m);
            continue;
        }
        res = g_strdup(a);
        if (ck)
            *with_cache = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(ck));
        break;
    }
    /* que no quede en la memoria de las entradas */
    gtk_entry_set_text(GTK_ENTRY(e1), "");
    if (e2)
        gtk_entry_set_text(GTK_ENTRY(e2), "");
    gtk_widget_destroy(d);
    return res;
}

static void
wipe(char *s)
{
    if (s) {
        volatile char *p = s;
        while (*p)
            *p++ = 0;
        g_free(s);
    }
}

void
migrate_export(GtkWindow *parent)
{
    char      *cfg = otter_config_dir(), *data = otter_data_dir();
    guint64    ncfg = dir_size(cfg), ndata = dir_size(data);
    char      *scfg = g_format_size(ncfg), *sdata = g_format_size(ndata), *intro, *pass;
    gboolean   with_cache = TRUE, v2, nc;
    GError    *err = NULL;
    GtkWidget *fc;
    char      *dest = NULL, *name, *gpg;
    GDateTime *now;
    Progress  *pr;

    if (!(gpg = find_gpg(&v2, &nc, &err))) {
        message(parent, GTK_MESSAGE_ERROR, _("Cannot export everything"), err->message);
        g_error_free(err);
        goto out;
    }
    g_free(gpg);
    intro = g_strdup_printf(
        _("One encrypted file with everything, to take OtterNews to another PC: the "
          "servers, identities, passwords, accepted certificates, read marks, feeds and "
          "preferences (%s), and the cache (%s, before compressing).\n\n"
          "It is encrypted with GnuPG (AES-256) with the password you choose here. Without "
          "it the file cannot be opened: if you forget it, there is no way back."),
        scfg, sdata);
    pass = ask_passphrase(parent, TRUE, intro, &with_cache);
    g_free(intro);
    if (!pass)
        goto out;

    fc = gtk_file_chooser_dialog_new(_("Export Everything"), parent,
                                     GTK_FILE_CHOOSER_ACTION_SAVE,
                                     GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                     GTK_STOCK_SAVE, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(fc), TRUE);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), g_get_home_dir());
    now = g_date_time_new_now_local();
    name = g_date_time_format(now, "otternews-todo-%Y-%m-%d.tar.gz.gpg");
    g_date_time_unref(now);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), name);
    g_free(name);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT)
        dest = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!dest) {
        wipe(pass);
        goto out;
    }

    {
        char *partial = g_strconcat(dest, ".parcial", NULL);
        running = g_cancellable_new();
        pr = progress_new(parent, _("Exporting everything…"), partial);
        g_free(partial);
        if (migrate_export_to(dest, pass, with_cache, &err)) {
            GStatBuf st;
            char    *sz, *t;
            progress_free(pr);
            g_stat(dest, &st);
            sz = g_format_size(st.st_size);
            t = g_strdup_printf(_("%s (%s).\n\nIn the other PC: File → Import Everything, "
                                  "with the same password. It can also be opened by hand "
                                  "with:\n\ngpg -d FILE | tar xz"), dest, sz);
            message(parent, GTK_MESSAGE_INFO, _("Everything was exported"), t);
            g_free(t);
            g_free(sz);
        } else {
            progress_free(pr);
            if (!g_error_matches(err, MIGRATE_ERROR, MIGRATE_ERR_CANCELLED))
                message(parent, GTK_MESSAGE_ERROR, _("Could not export everything"),
                        err->message);
            g_clear_error(&err);
        }
        g_clear_object(&running);
    }
    wipe(pass);
    g_free(dest);
out:
    g_free(scfg);
    g_free(sdata);
    g_free(cfg);
    g_free(data);
}

/* Borra una carpeta entera (la de trabajo de la importación) */
static void
remove_tree(const char *path)
{
    char *argv[] = { "rm", "-rf", "--", (char *) path, NULL };
    g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL, NULL,
                 NULL, NULL, NULL, NULL, NULL);
}

/* rename, o mv si están en discos distintos */
static gboolean
move_path(const char *from, const char *to, GError **err)
{
    char *argv[] = { "mv", "--", (char *) from, (char *) to, NULL };
    int   st = 0;
    if (g_rename(from, to) == 0)
        return TRUE;
    if (errno != EXDEV) {
        g_set_error(err, G_FILE_ERROR, g_file_error_from_errno(errno), "%s → %s: %s", from, to,
                    g_strerror(errno));
        return FALSE;
    }
    if (!g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, &st, err))
        return FALSE;
    return g_spawn_check_exit_status(st, err);
}

/* «otternews» → «otternews.anterior» (o «otternews.anterior-2», …) */
static char *
aside_name(const char *path)
{
    char *p = g_strconcat(path, ".anterior", NULL);
    int   n = 2;
    while (g_file_test(p, G_FILE_TEST_EXISTS)) {
        g_free(p);
        p = g_strdup_printf("%s.anterior-%d", path, n++);
    }
    return p;
}

static gboolean
has_settings(const char *cfg)
{
    static const char *const files[] = { "servers.conf", "feeds.conf", NULL };
    int i;
    for (i = 0; files[i]; i++) {
        char    *p = g_build_filename(cfg, files[i], NULL);
        gboolean e = g_file_test(p, G_FILE_TEST_EXISTS);
        g_free(p);
        if (e)
            return TRUE;
    }
    return FALSE;
}

void
migrate_import(GtkWindow *parent, void (*stop)(gpointer data), gpointer data)
{
    GtkWidget     *fc;
    GtkFileFilter *flt;
    char          *file = NULL, *pass = NULL, *staging = NULL, *parent_dir = NULL;
    char          *cfg = otter_config_dir(), *cache = otter_data_dir();
    char          *scfg = NULL, *scache = NULL, *old_cfg = NULL, *old_cache = NULL;
    GError        *err = NULL;
    Progress      *pr;
    GKeyFile      *kf;
    char          *info, *when = NULL, *host = NULL;
    gboolean       ok;

    fc = gtk_file_chooser_dialog_new(_("Import Everything"), parent,
                                     GTK_FILE_CHOOSER_ACTION_OPEN,
                                     GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                                     GTK_STOCK_OPEN, GTK_RESPONSE_ACCEPT, NULL);
    gtk_file_chooser_set_current_folder(GTK_FILE_CHOOSER(fc), g_get_home_dir());
    flt = gtk_file_filter_new();
    gtk_file_filter_set_name(flt, _("OtterNews exports (*.gpg)"));
    gtk_file_filter_add_pattern(flt, "*.gpg");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), flt);
    flt = gtk_file_filter_new();
    gtk_file_filter_set_name(flt, _("All files"));
    gtk_file_filter_add_pattern(flt, "*");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), flt);
    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT)
        file = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
    gtk_widget_destroy(fc);
    if (!file)
        goto out;

    /* la carpeta de trabajo, en el mismo disco que la caché: después se mueve
     * de un solo paso */
    parent_dir = g_path_get_dirname(cache);
    g_mkdir_with_parents(parent_dir, 0700);
    for (;;) {
        pass = ask_passphrase(parent, FALSE,
                              _("Write the password used when the file was exported."), NULL);
        if (!pass)
            goto out;
        staging = g_build_filename(parent_dir, "otternews-importar-XXXXXX", NULL);
        if (!g_mkdtemp_full(staging, 0700)) {
            message(parent, GTK_MESSAGE_ERROR, _("Could not import everything"),
                    g_strerror(errno));
            goto out;
        }
        running = g_cancellable_new();
        pr = progress_new(parent, _("Decrypting…"), NULL);
        ok = migrate_unpack(file, pass, staging, &err);
        progress_free(pr);
        g_clear_object(&running);
        wipe(pass);
        pass = NULL;
        if (ok)
            break;
        remove_tree(staging);
        g_free(staging);
        staging = NULL;
        if (g_error_matches(err, MIGRATE_ERROR, MIGRATE_ERR_CANCELLED)) {
            g_clear_error(&err);
            goto out;
        }
        message(parent, GTK_MESSAGE_ERROR, _("Could not import everything"), err->message);
        if (!g_error_matches(err, MIGRATE_ERROR, MIGRATE_ERR_PASSPHRASE)) {
            g_clear_error(&err);
            goto out;
        }
        g_clear_error(&err);     /* otra vez la contraseña */
    }

    scfg = g_build_filename(staging, "config", NULL);
    scache = g_build_filename(staging, "cache", NULL);
    info = g_build_filename(staging, INFO_NAME, NULL);
    kf = g_key_file_new();
    if (g_key_file_load_from_file(kf, info, G_KEY_FILE_NONE, NULL)) {
        when = g_key_file_get_string(kf, "otternews", "fecha", NULL);
        host = g_key_file_get_string(kf, "otternews", "equipo", NULL);
    }
    g_key_file_free(kf);
    g_free(info);
    if (!g_file_test(scfg, G_FILE_TEST_IS_DIR)) {
        message(parent, GTK_MESSAGE_ERROR, _("Could not import everything"),
                _("This is not an OtterNews export."));
        goto out;
    }

    /* lo que hay se reemplaza: preguntar si había algo */
    old_cfg = aside_name(cfg);
    old_cache = aside_name(cache);
    {
        GtkWidget *d;
        char      *sec;
        int        r;
        gboolean   had = has_settings(cfg);
        sec = had
            ? g_strdup_printf(_("Exported on %s in %s.\n\nWhat this PC has now is replaced, "
                                "but nothing is deleted: it stays in\n%s\n%s\n\nOtterNews "
                                "will restart."), when ? when : "?", host ? host : "?",
                              old_cfg, old_cache)
            : g_strdup_printf(_("Exported on %s in %s.\n\nOtterNews will restart."),
                              when ? when : "?", host ? host : "?");
        d = gtk_message_dialog_new(parent, GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION,
                                   GTK_BUTTONS_NONE, "%s", had
                                   ? _("Replace everything in this PC with the export?")
                                   : _("Import everything?"));
        gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s", sec);
        gtk_dialog_add_buttons(GTK_DIALOG(d), GTK_STOCK_CANCEL, GTK_RESPONSE_CANCEL,
                               _("_Import"), GTK_RESPONSE_ACCEPT, NULL);
        gtk_dialog_set_default_response(GTK_DIALOG(d), GTK_RESPONSE_ACCEPT);
        r = gtk_dialog_run(GTK_DIALOG(d));
        gtk_widget_destroy(d);
        g_free(sec);
        if (r != GTK_RESPONSE_ACCEPT)
            goto out;
    }

    /* desde acá, el programa no toca más sus archivos */
    if (stop)
        stop(data);
    if (g_file_test(cfg, G_FILE_TEST_EXISTS) && !move_path(cfg, old_cfg, &err))
        goto failed;
    if (!move_path(scfg, cfg, &err)) {
        move_path(old_cfg, cfg, NULL);       /* volver atrás */
        goto failed;
    }
    /* la caché vieja es de otros servidores (otros números): se aparta igual */
    if (g_file_test(cache, G_FILE_TEST_EXISTS) && !move_path(cache, old_cache, &err))
        goto failed;
    if (g_file_test(scache, G_FILE_TEST_IS_DIR) && !move_path(scache, cache, &err))
        goto failed;
    if (!has_settings(old_cfg)) {
        /* no había nada que guardar: no dejar carpetas .anterior de más */
        remove_tree(old_cfg);
        remove_tree(old_cache);
    }
    remove_tree(staging);

    /* de nuevo, con todo lo importado */
    if (saved_argv && saved_argv[0]) {
        execvp(saved_argv[0], saved_argv);
        g_warning("execvp %s: %s", saved_argv[0], g_strerror(errno));
    }
    _exit(0);

failed:
    /* volver a dejar todo como estaba, avisar y arrancar de nuevo */
    if (!g_file_test(cfg, G_FILE_TEST_EXISTS) && g_file_test(old_cfg, G_FILE_TEST_EXISTS))
        move_path(old_cfg, cfg, NULL);
    if (!g_file_test(cache, G_FILE_TEST_EXISTS) && g_file_test(old_cache, G_FILE_TEST_EXISTS))
        move_path(old_cache, cache, NULL);
    message(NULL, GTK_MESSAGE_ERROR, _("Could not import everything"), err->message);
    g_clear_error(&err);
    remove_tree(staging);
    if (saved_argv && saved_argv[0])
        execvp(saved_argv[0], saved_argv);
    _exit(1);

out:
    if (staging)
        remove_tree(staging);
    wipe(pass);
    g_free(file);
    g_free(staging);
    g_free(parent_dir);
    g_free(scfg);
    g_free(scache);
    g_free(old_cfg);
    g_free(old_cache);
    g_free(when);
    g_free(host);
    g_free(cfg);
    g_free(cache);
}
