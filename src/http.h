/* http.h - cliente HTTP/1.1 mínimo sobre GIO, para bajar canales RSS
 *
 * Solo GET. HTTPS con los certificados del sistema (glib-networking) y
 * SNI; redirecciones, «chunked», gzip y pedidos condicionales (ETag y
 * Last-Modified) para no volver a bajar un canal que no cambió.
 * Síncrono: se usa desde un hilo aparte.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_HTTP_H
#define OTTERNEWS_HTTP_H

#include <gio/gio.h>

#define HTTP_ERROR (http_error_quark())
GQuark http_error_quark(void);

/* Código de error: el estado HTTP (404, 500…) o 1 si la respuesta no se
 * entiende */

typedef struct {
    int     status;          /* 200, o 304 si no cambió desde etag/last_modified */
    GBytes *body;            /* NULL con 304 */
    char   *content_type;    /* en minúsculas, sin parámetros */
    char   *charset;         /* del Content-Type, o NULL */
    char   *etag;
    char   *last_modified;
    char   *final_url;       /* después de las redirecciones */
} HttpResponse;

HttpResponse *http_get(const char *url, const char *etag, const char *last_modified,
                       GCancellable *cancel, GError **err);
void          http_response_free(HttpResponse *r);

#endif
