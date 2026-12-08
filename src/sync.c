/* sync.c - la red, en segundo plano: un hilo por servidor
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "sync.h"
#include "nntp.h"
#include "store.h"
#include "mime.h"
#include "feeds.h"
#include "otternews.h"
#include "i18n.h"

#define IDLE_LOGOUT  240     /* segundos sin trabajo antes de desconectar */
#define OVER_CHUNK   500     /* artículos por pedido OVER */
#define BODY_CHUNK   20      /* mensajes por tanda al bajar un grupo entero */

/* ====================================================================
 * Eventos hacia el hilo principal
 * ==================================================================== */

typedef struct {
    SyncFunc func;
    gpointer data;
} Listener;

static GSList *listeners;

void
sync_add_listener(SyncFunc func, gpointer data)
{
    Listener *l = g_new0(Listener, 1);
    l->func = func;
    l->data = data;
    listeners = g_slist_append(listeners, l);
}

void
sync_remove_listener(SyncFunc func, gpointer data)
{
    GSList *it;
    for (it = listeners; it; it = it->next) {
        Listener *l = it->data;
        if (l->func == func && l->data == data) {
            listeners = g_slist_delete_link(listeners, it);
            g_free(l);
            return;
        }
    }
}

static void
event_free(SyncEvent *ev)
{
    g_free(ev->server);
    g_free(ev->group);
    g_free(ev->msgid);
    g_free(ev->text);
    g_free(ev->cert_fpr);
    g_free(ev->cert_info);
    g_free(ev);
}

static gboolean
dispatch(gpointer data)
{
    SyncEvent *ev = data;
    GSList    *copy = g_slist_copy(listeners), *it;

    /* copia: un oyente puede darse de baja mientras se reparte */
    for (it = copy; it; it = it->next)
        if (g_slist_find(listeners, it->data)) {
            Listener *l = it->data;
            l->func(ev, l->data);
        }
    g_slist_free(copy);
    event_free(ev);
    return FALSE;
}

static SyncEvent *
ev_new(SyncEventType type, const char *server)
{
    SyncEvent *ev = g_new0(SyncEvent, 1);
    ev->type = type;
    ev->server = g_strdup(server);
    return ev;
}

static void
emit(SyncEvent *ev)
{
    g_idle_add(dispatch, ev);
}

static void
emit_status(const char *sid, const char *fmt, ...)
{
    va_list    ap;
    SyncEvent *ev = ev_new(SYNC_EV_STATUS, sid);
    va_start(ap, fmt);
    ev->text = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    emit(ev);
}

/* ====================================================================
 * Trabajos
 * ==================================================================== */

typedef enum { JOB_POST, JOB_ARTICLE, JOB_LIST, JOB_GROUP, JOB_BODIES, JOB_FEED,
               JOB_QUIT } JobType;

typedef struct {
    JobType  type;        /* también es la prioridad: menor = antes */
    guint64  seq;
    char    *group, *msgid, *raw, *key, *url, *label;
    gint64   number;
    int      initial;
    guint    tag;
    /* JOB_BODIES: se vuelve a poner en la cola después de cada tanda, para
     * que lo que se abre pase adelante */
    GHashTable *skip;     /* los que el servidor ya no tiene */
    gint64   done, total;
    gboolean requeue;
} Job;

typedef struct {
    char           *id;
    GThread        *thread;
    GAsyncQueue    *queue;
    GMutex          lock;          /* protege lo de abajo hasta 'pending' */
    char           *host, *user, *pass, *tls_fpr;
    int             port;
    ServerSecurity  sec;
    GHashTable     *pending;       /* claves de trabajos en la cola */
    GHashTable     *cancel_bodies; /* grupos que ya no hay que bajar enteros */
    gint            urgent;        /* artículos o publicaciones esperando (atómico) */
    guint64         seq;
    gboolean        busy;
    gboolean        had_error;     /* algún trabajo falló desde el último IDLE */
    /* solo los usa el hilo */
    NntpConn       *conn;
    gboolean        failed;        /* credenciales o certificado: esperar datos nuevos */
    gboolean        feeds;         /* el hilo de los canales RSS: HTTP, sin NNTP */
} Worker;

static GHashTable *workers;   /* id → Worker* (hilo principal) */
static guint       next_tag = 1;

static void
job_free(Job *j)
{
    g_free(j->group);
    g_free(j->msgid);
    if (j->raw) {
        memset(j->raw, 0, strlen(j->raw));
        g_free(j->raw);
    }
    g_free(j->key);
    g_free(j->url);
    g_free(j->label);
    if (j->skip)
        g_hash_table_destroy(j->skip);
    g_free(j);
}

static gint
cmp_jobs(gconstpointer a, gconstpointer b, gpointer data)
{
    const Job *x = a, *y = b;
    if (x->type != y->type)
        return x->type < y->type ? -1 : 1;
    return x->seq < y->seq ? -1 : x->seq > y->seq;
}

static void
push(const char *sid, Job *j)
{
    Worker *w = workers ? g_hash_table_lookup(workers, sid) : NULL;

    if (!w) {
        job_free(j);
        return;
    }
    g_mutex_lock(&w->lock);
    if (j->key && g_hash_table_contains(w->pending, j->key)) {
        g_mutex_unlock(&w->lock);
        job_free(j);     /* ya está en la cola */
        return;
    }
    if (j->key)
        g_hash_table_add(w->pending, g_strdup(j->key));
    j->seq = w->seq++;
    g_mutex_unlock(&w->lock);
    if (j->type == JOB_ARTICLE || j->type == JOB_POST)
        g_atomic_int_inc(&w->urgent);
    g_async_queue_push_sorted(w->queue, j, cmp_jobs, NULL);
}

/* Desde el hilo: vuelve a poner un trabajo en la cola, detrás de los
 * que tengan su misma prioridad */
static void
requeue(Worker *w, Job *j)
{
    g_mutex_lock(&w->lock);
    if (j->key)
        g_hash_table_add(w->pending, g_strdup(j->key));
    j->seq = w->seq++;
    g_mutex_unlock(&w->lock);
    g_async_queue_push_sorted(w->queue, j, cmp_jobs, NULL);
}

static void
disconnect(Worker *w)
{
    if (w->conn)
        nntp_quit(w->conn);
    w->conn = NULL;
}

static gboolean
ensure_conn(Worker *w)
{
    char           *host, *user, *pass, *fpr, *cert_fpr = NULL, *cert_info = NULL;
    int             port;
    ServerSecurity  sec, used;
    GError         *err = NULL;

    if (w->conn)
        return TRUE;
    if (w->failed)
        return FALSE;

    g_mutex_lock(&w->lock);
    host = g_strdup(w->host); user = g_strdup(w->user);
    pass = g_strdup(w->pass); fpr = g_strdup(w->tls_fpr);
    port = w->port; sec = w->sec;
    g_mutex_unlock(&w->lock);

    if (user && *user && !pass) {
        /* hay usuario pero no contraseña: la interfaz la tiene que pedir */
        SyncEvent *ev = ev_new(SYNC_EV_AUTH_ERROR, w->id);
        ev->text = g_strdup(_("The password is missing"));
        emit(ev);
        w->failed = TRUE;
        goto out;
    }

    emit_status(w->id, _("Connecting to %s…"), host);
    used = sec;
    w->conn = nntp_connect(host, port, sec, fpr, NULL, &cert_fpr, &cert_info, &used, &err);
    if (w->conn && used != sec) {
        SyncEvent *ev = ev_new(SYNC_EV_SECURITY, w->id);
        g_mutex_lock(&w->lock);
        w->sec = used;           /* el puerto era de STARTTLS: recordarlo */
        g_mutex_unlock(&w->lock);
        ev->sec = used;
        emit(ev);
    }
    if (w->conn && !nntp_login(w->conn, user, pass, &err)) {
        nntp_quit(w->conn);
        w->conn = NULL;
    }
    if (!w->conn) {
        SyncEvent *ev = ev_new(SYNC_EV_ERROR, w->id);
        ev->text = g_strdup(err ? err->message : _("Unknown error"));
        if (err && err->domain == NNTP_ERROR && err->code == NNTP_ERROR_CERT) {
            ev->type = SYNC_EV_CERT_ERROR;
            ev->cert_fpr = cert_fpr; cert_fpr = NULL;
            ev->cert_info = cert_info; cert_info = NULL;
            w->failed = TRUE;
        } else if (err && err->domain == NNTP_ERROR && err->code == NNTP_ERROR_AUTH) {
            ev->type = SYNC_EV_AUTH_ERROR;
            w->failed = TRUE;
        }
        emit(ev);
    } else {
        SyncEvent *ev = ev_new(SYNC_EV_CONNECTED, w->id);
        ev->text = g_strdup(host);
        emit(ev);
    }
out:
    g_clear_error(&err);
    g_free(cert_fpr);
    g_free(cert_info);
    if (pass)
        memset(pass, 0, strlen(pass));
    g_free(host); g_free(user); g_free(pass); g_free(fpr);
    return w->conn != NULL;
}

static gboolean
do_list(Worker *w, GError **err)
{
    GPtrArray  *active, *infos;
    GHashTable *descs;
    guint       i;
    SyncEvent  *ev;

    emit_status(w->id, _("Downloading the list of groups…"));
    active = nntp_list_active(w->conn, err);
    if (!active)
        return FALSE;
    emit_status(w->id, _("Downloading the descriptions of %u groups…"), active->len);
    descs = nntp_list_newsgroups(w->conn, err);
    if (!descs) {
        g_ptr_array_free(active, TRUE);
        return FALSE;
    }
    infos = g_ptr_array_new_with_free_func((GDestroyNotify) group_info_free);
    for (i = 0; i < active->len; i++) {
        NntpActive *a = active->pdata[i];
        GroupInfo  *g = g_new0(GroupInfo, 1);
        g->name = g_strdup(a->name);
        g->low = a->low;
        g->high = a->high;
        g->status = a->status;
        g->desc = g_strdup(g_hash_table_lookup(descs, a->name));
        g_ptr_array_add(infos, g);
    }
    store_save_grouplist(w->id, infos);
    ev = ev_new(SYNC_EV_GROUPLIST, w->id);
    ev->count = infos->len;
    emit(ev);
    g_ptr_array_free(infos, TRUE);
    g_ptr_array_free(active, TRUE);
    g_hash_table_destroy(descs);
    return TRUE;
}

static void
collect_line(const char *line, gsize len, gpointer user)
{
    GString *s = user;
    g_string_append_len(s, line, len);
    g_string_append_c(s, '\n');
}

static gboolean
do_group(Worker *w, const Job *j, GError **err)
{
    gint64     count, low, high, cached, from, lo, got = 0;
    GString   *buf;
    SyncEvent *ev;

    if (!nntp_group(w->conn, j->group, &count, &low, &high, err))
        return FALSE;
    store_set_range(w->id, j->group, low, high);
    cached = store_over_max(w->id, j->group);
    if (cached > 0)
        from = MAX(cached + 1, low);
    else
        from = MAX(low, high - j->initial + 1);
    if (from < 1)
        from = 1;

    buf = g_string_new(NULL);
    for (lo = from; lo <= high; lo += OVER_CHUNK) {
        gint64 hi = MIN(lo + OVER_CHUNK - 1, high);
        if (high - from + 1 > OVER_CHUNK)
            emit_status(w->id, _("%s: headers %lld of %lld…"),
                        j->group, (long long) (lo - from), (long long) (high - from + 1));
        g_string_truncate(buf, 0);
        if (!nntp_over(w->conn, lo, hi, collect_line, buf, err)) {
            g_string_free(buf, TRUE);
            return FALSE;
        }
        if (buf->len) {
            const char *p;
            store_append_over(w->id, j->group, buf->str, buf->len);
            for (p = buf->str; (p = strchr(p, '\n')); p++)
                got++;
        }
    }
    g_string_free(buf, TRUE);
    store_expire_over(w->id, j->group, low);

    ev = ev_new(SYNC_EV_GROUP, w->id);
    ev->group = g_strdup(j->group);
    ev->low = low;
    ev->high = high;
    ev->count = got;
    ev->start = from;
    ev->first_time = cached == 0;
    ev->ok = TRUE;
    emit(ev);
    return TRUE;
}

static gboolean
do_article(Worker *w, const Job *j, GError **err)
{
    GBytes    *b;
    SyncEvent *ev;

    if (!store_has_article(w->id, j->msgid)) {
        b = nntp_article(w->conn, j->msgid, err);
        if (!b && j->number > 0 && j->group && *err && (*err)->domain == NNTP_ERROR &&
            (*err)->code == 430) {
            /* algunos servidores no buscan por Message-ID: por número */
            g_clear_error(err);
            if (nntp_group(w->conn, j->group, NULL, NULL, NULL, err)) {
                char *num = g_strdup_printf("%" G_GINT64_FORMAT, j->number);
                b = nntp_article(w->conn, num, err);
                g_free(num);
            }
        }
        if (!b)
            return FALSE;
        store_save_article(w->id, j->msgid, b);
        g_bytes_unref(b);
    }
    ev = ev_new(SYNC_EV_ARTICLE, w->id);
    ev->group = g_strdup(j->group);
    ev->msgid = g_strdup(j->msgid);
    ev->ok = TRUE;
    emit(ev);
    return TRUE;
}

/* Baja los mensajes del grupo que todavía no están en la caché, de a
 * BODY_CHUNK por vez */
static gboolean
do_bodies(Worker *w, Job *j, GError **err)
{
    GPtrArray *ovs;
    GPtrArray *missing;
    gboolean   cancel;
    guint      i, n = 0;
    SyncEvent *ev;

    g_mutex_lock(&w->lock);
    cancel = g_hash_table_remove(w->cancel_bodies, j->group);
    g_mutex_unlock(&w->lock);
    if (cancel)
        return TRUE;
    if (!j->skip)
        j->skip = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

    ovs = store_load_over(w->id, j->group);
    missing = g_ptr_array_new();
    for (i = 0; ovs && i < ovs->len; i++) {
        Overview *o = ovs->pdata[i];
        if (!g_hash_table_contains(j->skip, o->msgid) && !store_has_article(w->id, o->msgid))
            g_ptr_array_add(missing, o);
    }
    if (j->total == 0)
        j->total = missing->len;
    /* los más nuevos primero: son los que más probablemente se lean */
    for (i = missing->len; i > 0 && n < BODY_CHUNK; i--) {
        /* alguien abrió un tema: que pase primero */
        if (n > 0 && g_atomic_int_get(&w->urgent) > 0)
            break;
        Overview *o = missing->pdata[i - 1];
        GBytes   *b = nntp_article(w->conn, o->msgid, err);
        if (!b && *err && (*err)->domain == NNTP_ERROR && (*err)->code == 430) {
            /* el servidor ya no lo tiene: seguir con los demás */
            g_clear_error(err);
            g_hash_table_add(j->skip, g_strdup(o->msgid));
            n++;
            continue;
        }
        if (!b) {
            g_ptr_array_free(missing, TRUE);
            if (ovs)
                g_ptr_array_free(ovs, TRUE);
            return FALSE;
        }
        store_save_article(w->id, o->msgid, b);
        g_bytes_unref(b);
        j->done++;
        n++;
    }
    j->requeue = n < missing->len;
    if (j->requeue)
        emit_status(w->id, _("%s: downloading messages, %lld of %lld…"), j->group,
                    (long long) MIN(j->done + g_hash_table_size(j->skip), j->total),
                    (long long) j->total);
    else {
        ev = ev_new(SYNC_EV_BODIES, w->id);
        ev->group = g_strdup(j->group);
        ev->count = j->done;
        ev->high = g_hash_table_size(j->skip);   /* los que no estaban */
        ev->ok = TRUE;
        emit(ev);
    }
    g_ptr_array_free(missing, TRUE);
    if (ovs)
        g_ptr_array_free(ovs, TRUE);
    return TRUE;
}

static gboolean
do_post(Worker *w, const Job *j, GError **err)
{
    SyncEvent *ev;
    emit_status(w->id, _("Posting…"));
    if (!nntp_post(w->conn, j->raw, err))
        return FALSE;
    ev = ev_new(SYNC_EV_POSTED, w->id);
    ev->tag = j->tag;
    ev->ok = TRUE;
    emit(ev);
    return TRUE;
}

/* El error de un trabajo, con lo que hace falta para ubicarlo */
static void
emit_job_error(Worker *w, const Job *j, const char *text)
{
    SyncEvent *ev = ev_new(SYNC_EV_ERROR, w->id);
    if (j->type == JOB_ARTICLE)
        ev->type = SYNC_EV_ARTICLE;

    else if (j->type == JOB_POST)
        ev->type = SYNC_EV_POSTED;
    ev->group = g_strdup(j->group);
    ev->msgid = g_strdup(j->msgid);
    ev->tag = j->tag;
    ev->text = g_strdup(text);
    ev->ok = FALSE;
    emit(ev);
}

static gboolean
do_feed(Worker *w, const Job *j, GError **err)
{
    FeedResult r;
    SyncEvent *ev;

    emit_status(w->id, _("Updating “%s”…"), j->label ? j->label : j->group);
    if (!feeds_fetch(j->group, j->url, &r, err))
        return FALSE;
    ev = ev_new(SYNC_EV_GROUP, w->id);
    ev->group = g_strdup(j->group);
    ev->low = 1;
    ev->high = r.high;
    ev->count = r.added;
    ev->start = 1;
    ev->first_time = r.first_time;
    ev->text = g_strdup(r.title);       /* título del canal */
    ev->msgid = g_strdup(r.site);       /* y su sitio */
    ev->ok = TRUE;
    emit(ev);
    feed_result_clear(&r);
    return TRUE;
}

/* En el hilo de los canales todo está en la caché: no hay nada que bajar */
static gboolean
do_feed_article(Worker *w, const Job *j, GError **err)
{
    SyncEvent *ev;
    if (!store_has_article(w->id, j->msgid)) {
        g_set_error(err, g_quark_from_static_string("otternews-canales"), 1,
                    _("The entry is no longer in the cache"));
        return FALSE;
    }
    ev = ev_new(SYNC_EV_ARTICLE, w->id);
    ev->group = g_strdup(j->group);
    ev->msgid = g_strdup(j->msgid);
    ev->ok = TRUE;
    emit(ev);
    return TRUE;
}

static gpointer
worker_main(gpointer data)
{
    Worker *w = data;

    for (;;) {
        Job     *j = g_async_queue_timeout_pop(w->queue, (guint64) IDLE_LOGOUT * G_USEC_PER_SEC);
        GError  *err = NULL;
        gboolean ok = TRUE, empty;
        int      attempt;

        if (!j) {             /* mucho rato sin trabajo: cortar la conexión */
            disconnect(w);
            continue;
        }
        if (j->type == JOB_QUIT) {
            job_free(j);
            break;
        }
        if (j->type == JOB_ARTICLE || j->type == JOB_POST)
            g_atomic_int_add(&w->urgent, -1);
        g_mutex_lock(&w->lock);
        if (j->key)
            g_hash_table_remove(w->pending, j->key);
        w->busy = TRUE;
        g_mutex_unlock(&w->lock);

        if (w->feeds) {
            ok = j->type == JOB_FEED ? do_feed(w, j, &err)
               : j->type == JOB_ARTICLE ? do_feed_article(w, j, &err) : TRUE;
            attempt = 2;
        }
        /* un reintento si se cayó la conexión en el medio */
        for (attempt = w->feeds ? 2 : 0; attempt < 2; attempt++) {
            if (!ensure_conn(w)) {
                ok = FALSE;
                break;
            }
            switch (j->type) {
            case JOB_LIST:    ok = do_list(w, &err); break;
            case JOB_GROUP:   ok = do_group(w, j, &err); break;
            case JOB_ARTICLE: ok = do_article(w, j, &err); break;
            case JOB_POST:    ok = do_post(w, j, &err); break;
            case JOB_BODIES:  ok = do_bodies(w, j, &err); break;
            default: break;
            }
            /* éxito, o el servidor dijo que no (código NNTP): no reintentar.
             * Publicar tampoco se reintenta: podría salir dos veces. */
            if (ok || (err && err->domain == NNTP_ERROR && err->code >= 100) ||
                j->type == JOB_POST)
                break;
            disconnect(w);
            if (attempt == 0)
                g_clear_error(&err);
        }
        if (!ok)
            w->had_error = TRUE;
        if (!ok)
            emit_job_error(w, j, err ? err->message
                                     : (w->failed ? _("Could not connect to the server")
                                                  : _("Connection error")));
        g_clear_error(&err);
        if (ok && j->requeue) {
            j->requeue = FALSE;
            requeue(w, j);       /* la próxima tanda, después de lo urgente */
        } else {
            job_free(j);
        }

        g_mutex_lock(&w->lock);
        empty = g_async_queue_length(w->queue) <= 0;
        w->busy = !empty;
        g_mutex_unlock(&w->lock);
        if (empty) {
            SyncEvent *ev = ev_new(SYNC_EV_IDLE, w->id);
            ev->ok = !w->had_error;
            w->had_error = FALSE;
            emit(ev);
        }
    }
    disconnect(w);
    return NULL;
}

/* ====================================================================
 * API (hilo principal)
 * ==================================================================== */

static void
worker_free(Worker *w)
{
    Job *q = g_new0(Job, 1);
    q->type = JOB_QUIT;
    q->seq = G_MAXUINT64;
    g_async_queue_push_sorted(w->queue, q, cmp_jobs, NULL);
    g_thread_join(w->thread);
    g_async_queue_unref(w->queue);
    g_mutex_clear(&w->lock);
    if (w->pass) {
        memset(w->pass, 0, strlen(w->pass));
        g_free(w->pass);
    }
    g_hash_table_destroy(w->pending);
    g_hash_table_destroy(w->cancel_bodies);
    g_free(w->id); g_free(w->host); g_free(w->user); g_free(w->tls_fpr);
    g_free(w);
}

void
sync_shutdown(void)
{
    if (workers) {
        g_hash_table_destroy(workers);   /* cada hilo hace QUIT y termina */
        workers = NULL;
    }
}

static Worker *
worker_new(const char *id)
{
    Worker *w = g_new0(Worker, 1);
    w->id = g_strdup(id);
    w->queue = g_async_queue_new_full((GDestroyNotify) job_free);
    w->pending = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    w->cancel_bodies = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    g_mutex_init(&w->lock);
    g_hash_table_insert(workers, w->id, w);
    return w;
}

void
sync_start_feeds(void)
{
    Worker *w;
    if (!workers)
        workers = g_hash_table_new_full(g_str_hash, g_str_equal, NULL,
                                        (GDestroyNotify) worker_free);
    if (g_hash_table_contains(workers, OTTER_FEEDS_ID))
        return;
    w = worker_new(OTTER_FEEDS_ID);
    w->feeds = TRUE;
    w->thread = g_thread_new("otternews-canales", worker_main, w);
}

void
sync_feed(const char *feed_id, const char *url, const char *label)
{
    Job *j = g_new0(Job, 1);
    sync_start_feeds();
    j->type = JOB_FEED;
    j->group = g_strdup(feed_id);
    j->url = g_strdup(url);
    j->label = g_strdup(label);
    j->key = g_strconcat("f:", feed_id, NULL);
    push(OTTER_FEEDS_ID, j);
}

void
sync_start(const Server *s, const char *password)
{
    Worker *w;

    if (!workers)
        workers = g_hash_table_new_full(g_str_hash, g_str_equal, NULL,
                                        (GDestroyNotify) worker_free);
    w = g_hash_table_lookup(workers, s->id);
    if (!w) {
        w = worker_new(s->id);
        w->thread = g_thread_new("otternews-nntp", worker_main, w);
    }
    g_mutex_lock(&w->lock);
    g_free(w->host); g_free(w->user); g_free(w->tls_fpr);
    if (w->pass) {
        memset(w->pass, 0, strlen(w->pass));
        g_free(w->pass);
    }
    w->host = g_strdup(s->host);
    w->port = s->port;
    w->sec = s->security;
    w->user = g_strdup(s->user);
    w->pass = g_strdup(password);
    w->tls_fpr = g_strdup(s->tls_fpr);
    w->failed = FALSE;    /* datos nuevos: se puede volver a intentar */
    g_mutex_unlock(&w->lock);
}

void
sync_stop(const char *id)
{
    if (workers)
        g_hash_table_remove(workers, id);
}

gboolean
sync_running(const char *id)
{
    return workers && g_hash_table_contains(workers, id);
}

gboolean
sync_busy(const char *id)
{
    Worker  *w = workers ? g_hash_table_lookup(workers, id) : NULL;
    gboolean b;
    if (!w)
        return FALSE;
    g_mutex_lock(&w->lock);
    b = w->busy || g_async_queue_length(w->queue) > 0;
    g_mutex_unlock(&w->lock);
    return b;
}

void
sync_list_groups(const char *sid)
{
    Job *j = g_new0(Job, 1);
    j->type = JOB_LIST;
    j->key = g_strdup("lista");
    push(sid, j);
}

void
sync_group(const char *sid, const char *group, int initial)
{
    Job *j = g_new0(Job, 1);
    j->type = JOB_GROUP;
    j->group = g_strdup(group);
    j->initial = initial > 0 ? initial : 300;
    j->key = g_strconcat("g:", group, NULL);
    push(sid, j);
}

void
sync_article(const char *sid, const char *group, const char *msgid, gint64 number)
{
    Job *j = g_new0(Job, 1);
    j->type = JOB_ARTICLE;
    j->group = g_strdup(group);
    j->msgid = g_strdup(msgid);
    j->number = number;
    j->key = g_strconcat("a:", msgid, NULL);
    push(sid, j);
}

void
sync_bodies(const char *sid, const char *group)
{
    Worker *w = workers ? g_hash_table_lookup(workers, sid) : NULL;
    Job    *j;
    if (!w)
        return;
    g_mutex_lock(&w->lock);
    g_hash_table_remove(w->cancel_bodies, group);
    g_mutex_unlock(&w->lock);
    j = g_new0(Job, 1);
    j->type = JOB_BODIES;
    j->group = g_strdup(group);
    j->key = g_strconcat("b:", group, NULL);
    push(sid, j);
}

void
sync_cancel_bodies(const char *sid, const char *group)
{
    Worker *w = workers ? g_hash_table_lookup(workers, sid) : NULL;
    if (!w)
        return;
    /* el que esté en la cola o bajando lo ve y para; sync_bodies lo borra */
    g_mutex_lock(&w->lock);
    g_hash_table_add(w->cancel_bodies, g_strdup(group));
    g_mutex_unlock(&w->lock);
}

guint
sync_post(const char *sid, const char *raw)
{
    Job  *j = g_new0(Job, 1);
    guint tag = next_tag++;
    j->type = JOB_POST;
    j->raw = g_strdup(raw);
    j->tag = tag;
    push(sid, j);     /* desde acá 'j' puede estar liberado */
    return tag;
}

/* ====================================================================
 * Probar conexión
 * ==================================================================== */

typedef struct {
    Server        *s;
    SyncTestFunc   func;
    gpointer       data;
    SyncTestResult r;
} TestJob;

static gboolean
test_done(gpointer data)
{
    TestJob *t = data;
    t->func(&t->r, t->data);
    g_free(t->r.text);
    g_free(t->r.cert_fpr);
    g_free(t->r.cert_info);
    server_free(t->s);
    g_free(t);
    return FALSE;
}

static gpointer
test_thread(gpointer data)
{
    TestJob        *t = data;
    GError         *err = NULL;
    ServerSecurity  used = t->s->security;
    NntpConn       *c;

    c = nntp_connect(t->s->host, t->s->port, t->s->security, t->s->tls_fpr, NULL,
                     &t->r.cert_fpr, &t->r.cert_info, &used, &err);
    if (c && !nntp_login(c, t->s->user, t->s->password, &err)) {
        nntp_quit(c);
        c = NULL;
    }
    t->r.used_sec = used;
    if (!c) {
        t->r.ok = FALSE;
        t->r.text = g_strdup(err ? err->message : _("Unknown error"));
        t->r.cert_error = err && err->domain == NNTP_ERROR && err->code == NNTP_ERROR_CERT;
        t->r.auth_error = err && err->domain == NNTP_ERROR && err->code == NNTP_ERROR_AUTH;
    } else {
        GString *s = g_string_new(NULL);
        char   **caps = nntp_capabilities(c);
        g_string_append_printf(s, _("Connected (%s). %s"),
                               server_security_name(used),
                               nntp_posting_allowed(c) ? _("Posting is allowed.")
                                                       : _("Read only."));
        if (nntp_authenticated(c))
            g_string_append(s, _(" Logged in."));
        if (*nntp_greeting(c))
            g_string_append_printf(s, "\n%s", nntp_greeting(c));
        if (caps && caps[0]) {
            char *j = g_strjoinv(" ", caps);
            g_string_append_printf(s, _("\nCapabilities: %s"), j);
            g_free(j);
        }
        t->r.ok = TRUE;
        t->r.text = g_string_free(s, FALSE);
        nntp_quit(c);
    }
    g_clear_error(&err);
    g_idle_add(test_done, t);
    return NULL;
}

void
sync_test_connection(const Server *s, SyncTestFunc func, gpointer data)
{
    TestJob *t = g_new0(TestJob, 1);
    t->s = server_copy(s);
    t->func = func;
    t->data = data;
    g_thread_unref(g_thread_new("otternews-prueba", test_thread, t));
}

/* ====================================================================
 * Probar un canal (al agregarlo)
 * ==================================================================== */

typedef struct {
    char              *url;
    SyncFeedTestFunc   func;
    gpointer           data;
    SyncFeedTestResult r;
} FeedTest;

static gboolean
feed_test_done(gpointer data)
{
    FeedTest *t = data;
    t->func(&t->r, t->data);
    g_free(t->r.url);
    g_free(t->r.title);
    g_free(t->r.site);
    g_free(t->r.error);
    g_free(t->url);
    g_free(t);
    return FALSE;
}

static gpointer
feed_test_thread(gpointer data)
{
    FeedTest *t = data;
    GError   *err = NULL;
    t->r.ok = feeds_probe(t->url, &t->r.url, &t->r.title, &t->r.site, &t->r.items, &err);
    if (!t->r.ok)
        t->r.error = g_strdup(err ? err->message : _("Unknown error"));
    g_clear_error(&err);
    g_idle_add(feed_test_done, t);
    return NULL;
}

void
sync_test_feed(const char *url, SyncFeedTestFunc func, gpointer data)
{
    FeedTest *t = g_new0(FeedTest, 1);
    t->url = g_strdup(url);
    t->func = func;
    t->data = data;
    g_thread_unref(g_thread_new("otternews-canal", feed_test_thread, t));
}
