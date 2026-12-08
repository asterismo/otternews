/* mainwin.h - ventana principal: servidores y grupos | temas | tema abierto
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_MAINWIN_H
#define OTTERNEWS_MAINWIN_H

typedef struct _MainWin MainWin;

MainWin *mainwin_new(void);
void     mainwin_start(MainWin *mw);    /* conectar y, la primera vez, ofrecer un servidor */

#endif
