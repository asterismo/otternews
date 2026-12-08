/* threader.h - temas tipo foro a partir de los encabezados (algoritmo de
 * Jamie Zawinski, https://www.jwz.org/doc/threading.html, simplificado):
 * primero por References y después por asunto, para las respuestas que
 * perdieron las referencias.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_THREADER_H
#define OTTERNEWS_THREADER_H

#include <glib.h>
#include "mime.h"

typedef struct {
    Overview *ov;
    int       depth;      /* 0 = el que abrió el tema */
    Overview *parent;     /* al que responde, o NULL */
} TPost;

typedef struct {
    char      *root_id;   /* Message-ID de la raíz: identifica el tema */
    char      *subject;   /* sin "Re:" */
    Overview  *starter;
    GPtrArray *tree;      /* TPost*: en profundidad, hijos por fecha (vista árbol) */
    gint64     last;      /* fecha del último mensaje */
} Topic;

/* 'overviews' (Overview*) no se copia: tiene que vivir más que los temas.
 * Devuelve Topic*, el de actividad más reciente primero. */
GPtrArray *threader_build(GPtrArray *overviews);

/* Los mensajes del tema en orden cronológico (vista conversación).
 * Devuelve TPost* que apuntan a los de topic->tree (no liberarlos). */
GPtrArray *topic_chronological(const Topic *t);

#endif
