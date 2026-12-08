/* sync.h - la red, en segundo plano
 *
 * Cada servidor tiene un hilo propio con su conexión NNTP. La interfaz le
 * encarga trabajos (lista de grupos, encabezados nuevos, un artículo,
 * publicar) y recibe eventos en el hilo principal. Los artículos que se
 * abren y las publicaciones pasan adelante de las actualizaciones.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_SYNC_H
#define OTTERNEWS_SYNC_H

#include <glib.h>
#include "server.h"

typedef enum {
    SYNC_EV_STATUS,       /* texto de progreso */
    SYNC_EV_CONNECTED,    /* conectado (y autenticado) */
    SYNC_EV_ERROR,        /* error: 'text' (y 'group'/'msgid' si viene de ahí) */
    SYNC_EV_AUTH_ERROR,   /* usuario/contraseña rechazados o faltan */
    SYNC_EV_CERT_ERROR,   /* certificado no confiable: cert_fpr, cert_info */
    SYNC_EV_SECURITY,     /* el puerto pedía otra seguridad: 'sec' */
    SYNC_EV_GROUPLIST,    /* se guardó la lista de grupos: 'count' */
    SYNC_EV_GROUP,        /* encabezados al día: group, low, high, count, start */
    SYNC_EV_ARTICLE,      /* artículo en caché (ok) o error: msgid, text */
    SYNC_EV_POSTED,       /* publicación 'tag': ok o error en 'text' */
    SYNC_EV_BODIES,       /* grupo bajado entero: count bajados, high que no estaban */
    SYNC_EV_IDLE          /* no quedan trabajos pendientes (ok: sin errores) */
} SyncEventType;

typedef struct {
    SyncEventType  type;
    char          *server;
    char          *group;
    char          *msgid;
    char          *text;
    gboolean       ok;
    gint64         low, high, count;
    gint64         start;      /* SYNC_EV_GROUP: primer número que se pidió */
    gboolean       first_time; /* SYNC_EV_GROUP: el grupo no tenía caché */
    guint          tag;
    int            sec;        /* ServerSecurity */
    char          *cert_fpr, *cert_info;
} SyncEvent;

typedef void (*SyncFunc)(const SyncEvent *ev, gpointer data);

void      sync_add_listener(SyncFunc func, gpointer data);
void      sync_remove_listener(SyncFunc func, gpointer data);
void      sync_shutdown(void);

/* Arranca (o actualiza) el hilo del servidor con sus datos actuales */
void      sync_start(const Server *s, const char *password);
void      sync_stop(const char *server_id);
gboolean  sync_running(const char *server_id);
gboolean  sync_busy(const char *server_id);

void      sync_list_groups(const char *server_id);
/* initial: cuántos artículos bajar la primera vez que se abre el grupo */
void      sync_group(const char *server_id, const char *group, int initial);
void      sync_article(const char *server_id, const char *group, const char *msgid,
                       gint64 number);
guint     sync_post(const char *server_id, const char *raw);
/* Baja todos los mensajes del grupo que tienen encabezado en la caché y
 * todavía no están bajados (para leer sin conexión y buscar en el texto).
 * Va por tandas detrás de todo lo demás; avisa con SYNC_EV_STATUS y, al
 * terminar, SYNC_EV_BODIES. */
void      sync_bodies(const char *server_id, const char *group);
void      sync_cancel_bodies(const char *server_id, const char *group);

/* Canales RSS: un hilo aparte (id OTTER_FEEDS_ID) que baja por HTTP.
 * Al terminar manda SYNC_EV_GROUP con group = id del canal, text = su
 * título y msgid = su sitio. */
void      sync_start_feeds(void);
void      sync_feed(const char *feed_id, const char *url, const char *label);

typedef struct {
    gboolean  ok;
    char     *url;      /* la del canal (puede ser otra que la escrita) */
    char     *title, *site, *error;
    guint     items;
} SyncFeedTestResult;

typedef void (*SyncFeedTestFunc)(const SyncFeedTestResult *r, gpointer data);
void      sync_test_feed(const char *url, SyncFeedTestFunc func, gpointer data);

/* «Probar conexión»: conecta, se autentica y sale, en un hilo aparte */
typedef struct {
    gboolean  ok;
    char     *text;            /* resumen o mensaje de error */
    gboolean  cert_error;
    char     *cert_fpr, *cert_info;
    gboolean  auth_error;
    int       used_sec;
} SyncTestResult;

typedef void (*SyncTestFunc)(const SyncTestResult *r, gpointer data);
void      sync_test_connection(const Server *s, SyncTestFunc func, gpointer data);

#endif
