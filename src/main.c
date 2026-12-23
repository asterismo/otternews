/* main.c - OtterNews: lector de grupos de noticias (Usenet/NNTP) en GTK2
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 *
 * Este programa es software libre: podés redistribuirlo y/o modificarlo
 * bajo los términos de la Licencia Pública General GNU publicada por la
 * Free Software Foundation, versión 3 o (a tu elección) cualquier
 * versión posterior. Se distribuye SIN NINGUNA GARANTÍA. Ver COPYING.
 */
#include <locale.h>
#include <string.h>
#include <gtk/gtk.h>
#include "mainwin.h"
#include "tbstyle.h"
#include "server.h"
#include "feeds.h"
#include "offline.h"
#include "migrate.h"
#include "prefs.h"
#include "icons.h"
#include "otternews.h"
#include "i18n.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share"
#endif

int
main(int argc, char **argv)
{
    MainWin *mw;

    setlocale(LC_ALL, "");
    /* sin instalar, las traducciones de ./locale (las que arma make) */
    {
        char *mo = g_build_filename("locale", "es", "LC_MESSAGES", GETTEXT_PACKAGE ".mo", NULL);
        char *inst = g_build_filename(LOCALEDIR, "es", "LC_MESSAGES", GETTEXT_PACKAGE ".mo", NULL);
        if (g_file_test(mo, G_FILE_TEST_EXISTS) && !g_file_test(inst, G_FILE_TEST_EXISTS))
            bindtextdomain(GETTEXT_PACKAGE, "locale");
        else
            bindtextdomain(GETTEXT_PACKAGE, LOCALEDIR);
        g_free(mo);
        g_free(inst);
    }
    bind_textdomain_codeset(GETTEXT_PACKAGE, "UTF-8");
    textdomain(GETTEXT_PACKAGE);
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        g_print(_("Usage: %s\n\nNewsgroup (Usenet/NNTP) and RSS/Atom feed "
                  "reader, text only.\nSettings in ~/.config/otternews/, "
                  "cache in ~/.local/share/otternews/.\n"),
                argv[0]);
        return 0;
    }
    if (argc > 1 && (!strcmp(argv[1], "-v") || !strcmp(argv[1], "--version"))) {
        g_print("OtterNews %s\n", OTTER_VERSION);
        return 0;
    }
    migrate_set_argv(argv);      /* para reiniciar después de «Importar todo» */
    gtk_init(&argc, &argv);
    tbstyle_init("otternews");   /* barra normal o compacta */
    g_set_application_name("OtterNews");
    g_set_prgname("otternews");

    /* Ícono: el instalado, o el de ./data/icons si se ejecuta sin instalar */
    gtk_icon_theme_append_search_path(gtk_icon_theme_get_default(), DATADIR "/icons");
    gtk_icon_theme_append_search_path(gtk_icon_theme_get_default(), "data/icons");
    gtk_window_set_default_icon_name("otternews");
    icons_register();

    prefs_load();
    servers_load();
    feeds_load();
    offline_load();
    mw = mainwin_new();
    mainwin_start(mw);
    gtk_main();
    return 0;
}
