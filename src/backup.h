/* backup.h - exportar e importar la configuración (respaldo)
 *
 * Un solo archivo de texto (formato GKeyFile, como servers.conf) con los
 * servidores y sus identidades, las suscripciones y marcas de leído de
 * cada uno (.newsrc), los canales RSS (sin marcas) y las preferencias. Las contraseñas van solo si se
 * pide. Se escribe con permisos 0600.
 *
 * Importar no borra nada: suma. Un servidor del respaldo que ya existe
 * (mismo servidor, puerto y usuario) se actualiza; si no, se agrega. Las
 * suscripciones y marcas de leído se juntan con las que ya había.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_BACKUP_H
#define OTTERNEWS_BACKUP_H

#include <glib.h>

typedef struct {
    guint     servers;
    guint     feeds;       /* canales RSS */
    gboolean  passwords;
    char     *date;        /* cuándo se hizo, o NULL */
    char     *version;     /* versión de OtterNews que lo hizo */
} BackupInfo;

gboolean backup_export(const char *path, gboolean with_passwords, GError **err);
/* Lee lo básico para mostrarlo antes de importar */
gboolean backup_peek(const char *path, BackupInfo *info, GError **err);
void     backup_info_clear(BackupInfo *info);
/* added/updated cuentan servidores y canales */
gboolean backup_import(const char *path, gboolean with_prefs, guint *added, guint *updated,
                       GError **err);

#endif
