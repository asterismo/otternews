/* migrate.h - llevar todo OtterNews a otra PC
 *
 * «Exportar todo» guarda en un solo archivo la configuración (servidores,
 * identidades, contraseñas, certificados, marcas de leído, canales,
 * preferencias) y, si se quiere, la caché (los mensajes y entradas ya
 * bajados). El archivo es un .tar.gz cifrado con GnuPG en modo simétrico
 * (AES-256, con contraseña), así que también se puede abrir a mano:
 *
 *     gpg -d otternews-todo.tar.gz.gpg | tar xz
 *
 * «Importar todo» lo descifra en una carpeta aparte, lo revisa y recién
 * entonces reemplaza lo de esta PC (lo que había queda en *.anterior) y
 * reinicia el programa.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_MIGRATE_H
#define OTTERNEWS_MIGRATE_H

#include <gtk/gtk.h>

/* Para poder reiniciar después de importar */
void migrate_set_argv(char **argv);

void migrate_export(GtkWindow *parent);

/* 'stop' se llama justo antes de reemplazar los archivos: tiene que
 * dejar de usar la configuración y la caché (y no guardar nada al salir).
 * Después el programa se vuelve a ejecutar solo. */
void migrate_import(GtkWindow *parent, void (*stop)(gpointer data), gpointer data);

/* La parte sin ventanas, para las pruebas. Devuelven al terminar. */
gboolean migrate_export_to(const char *dest, const char *passphrase, gboolean with_cache,
                           GError **err);
/* Descifra y abre el archivo en 'staging' (que tiene que existir y estar
 * vacía): quedan staging/config, staging/cache (si se exportó) y
 * staging/otternews-todo.txt */
gboolean migrate_unpack(const char *file, const char *passphrase, const char *staging,
                        GError **err);

#endif
