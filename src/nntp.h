/* nntp.h - cliente NNTP mínimo sobre GIO (RFC 3977, 4642, 4643)
 *
 * Síncrono: se usa desde un hilo aparte. Solo texto: lista de grupos,
 * encabezados (OVER/XOVER), artículos sueltos y publicar.
 *
 * TLS con verificación de certificados del sistema (glib-networking). Un
 * certificado no confiable se puede aceptar por su huella SHA-256.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_NNTP_H
#define OTTERNEWS_NNTP_H

#include <gio/gio.h>
#include "server.h"

#define NNTP_ERROR (nntp_error_quark())
GQuark nntp_error_quark(void);

/* Los códigos de error son los de la respuesta del servidor (411, 430,
 * 440, 441…) o estos, propios: */
typedef enum {
    NNTP_ERROR_PROTOCOL = 1,   /* respuesta inesperada o conexión cortada */
    NNTP_ERROR_AUTH,           /* usuario o contraseña rechazados */
    NNTP_ERROR_CERT,           /* certificado no confiable (ver cert_*) */
    NNTP_ERROR_NO_TLS          /* se pidió STARTTLS y el servidor no lo ofrece */
} NntpLocalError;

typedef struct _NntpConn NntpConn;

typedef struct {
    char   *name;
    gint64  low, high;
    char    status;            /* 'y' se puede publicar, 'm' moderado, 'n' no */
} NntpActive;

/* Conecta, negocia TLS si corresponde y lee las capacidades. Si el
 * certificado no es confiable devuelve NULL con NNTP_ERROR_CERT y deja la
 * huella y una descripción en *cert_fpr y *cert_info. Si con TLS directo el
 * puerto resultó ser de texto plano, se usa STARTTLS (nunca sin cifrar) y
 * *used_sec lo indica. */
NntpConn   *nntp_connect(const char *host, int port, ServerSecurity sec,
                         const char *trusted_fpr, GCancellable *cancel,
                         char **cert_fpr, char **cert_info,
                         ServerSecurity *used_sec, GError **err);
/* AUTHINFO USER/PASS. Con usuario vacío no hace nada. Queda guardado para
 * reautenticar si el servidor lo pide (480) más adelante. */
gboolean    nntp_login(NntpConn *c, const char *user, const char *pass, GError **err);
void        nntp_quit(NntpConn *c);         /* QUIT y libera */

gboolean    nntp_posting_allowed(NntpConn *c);
gboolean    nntp_authenticated(NntpConn *c);
const char *nntp_greeting(NntpConn *c);
char      **nntp_capabilities(NntpConn *c);  /* no liberar */

GPtrArray  *nntp_list_active(NntpConn *c, GError **err);         /* NntpActive* */
/* LIST NEWSGROUPS: nombre → descripción (UTF-8). Vacío si no lo soporta. */
GHashTable *nntp_list_newsgroups(NntpConn *c, GError **err);
gboolean    nntp_group(NntpConn *c, const char *group, gint64 *count,
                       gint64 *low, gint64 *high, GError **err);

/* OVER (o XOVER) lo-hi del grupo actual; llama a 'each' con cada línea */
typedef void (*NntpLineFunc)(const char *line, gsize len, gpointer user);
gboolean    nntp_over(NntpConn *c, gint64 lo, gint64 hi, NntpLineFunc each,
                      gpointer user, GError **err);

/* ARTICLE por Message-ID ("<...>") o por número del grupo actual.
 * Devuelve el artículo tal cual, con \n de fin de línea. */
GBytes     *nntp_article(NntpConn *c, const char *id, GError **err);

/* POST: 'raw' son encabezados + línea vacía + cuerpo, con \n */
gboolean    nntp_post(NntpConn *c, const char *raw, GError **err);

void        nntp_active_free(NntpActive *a);

#endif
