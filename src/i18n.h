/* i18n.h - traducciones con gettext
 *
 * Los textos del código están en inglés; el español y los demás idiomas
 * están en po/.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTER_I18N_H
#define OTTER_I18N_H

#include <libintl.h>

#define GETTEXT_PACKAGE "otternews"
#define _(s)  gettext(s)
#define N_(s) (s)

#ifndef LOCALEDIR
#define LOCALEDIR "/usr/local/share/locale"
#endif

#endif
