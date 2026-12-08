/* compose.h - escribir un tema nuevo o una respuesta (texto plano UTF-8)
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_COMPOSE_H
#define OTTERNEWS_COMPOSE_H

#include <gtk/gtk.h>
#include "server.h"

typedef struct {
    const char  *newsgroups;    /* "a,b" */
    const char  *followup_to;   /* o NULL */
    const char  *subject;       /* o NULL (tema nuevo) */
    char       **refs;          /* References de la respuesta, o NULL */
    const char  *quote;         /* texto citado para empezar, o NULL */
    const char  *note;          /* aviso arriba de la ventana, o NULL */
} ComposeInit;

/* Se llama cuando el servidor aceptó el artículo */
typedef void (*ComposeSentFunc)(const char *server_id, const char *newsgroups,
                                gpointer data);

void compose_open(GtkWindow *parent, const Server *s, const ComposeInit *init,
                  ComposeSentFunc sent, gpointer data);

#endif
