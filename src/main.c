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
#include "server.h"
#include "feeds.h"
#include "prefs.h"
#include "icons.h"
#include "otternews.h"

#ifndef DATADIR
#define DATADIR "/usr/local/share"
#endif

int
main(int argc, char **argv)
{
    MainWin *mw;

    setlocale(LC_ALL, "");
    if (argc > 1 && (!strcmp(argv[1], "-h") || !strcmp(argv[1], "--help"))) {
        g_print("Uso: %s\n\nLector de grupos de noticias (Usenet/NNTP) y canales RSS/Atom, solo texto.\n"
                "Configuración en ~/.config/otternews/, caché en ~/.local/share/otternews/.\n",
                argv[0]);
        return 0;
    }
    if (argc > 1 && (!strcmp(argv[1], "-v") || !strcmp(argv[1], "--version"))) {
        g_print("OtterNews %s\n", OTTER_VERSION);
        return 0;
    }
    gtk_init(&argc, &argv);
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
    mw = mainwin_new();
    mainwin_start(mw);
    gtk_main();
    return 0;
}
