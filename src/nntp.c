/* nntp.c - cliente NNTP mínimo sobre GIO
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <stdlib.h>
#include <string.h>
#include "nntp.h"
#include "mime.h"
#include "i18n.h"

#define IO_TIMEOUT 30   /* segundos */

GQuark
nntp_error_quark(void)
{
    return g_quark_from_static_string("otternews-nntp");
}

struct _NntpConn {
    GSocketConnection *sock;
    GIOStream         *io;      /* sock o la conexión TLS encima */
    GDataInputStream  *in;
    GOutputStream     *out;
    GCancellable      *cancel;
    char              *host;
    char              *greeting;
    gboolean           posting;
    char             **caps;    /* primera palabra de cada línea, en mayúsculas */
    char              *user, *pass;
    gboolean           authed, in_auth;
};

/* ====================================================================
 * Entrada/salida
 * ==================================================================== */

static char *
read_line(NntpConn *c, gsize *len, GError **err)
{
    gsize  n = 0;
    char  *line = g_data_input_stream_read_line(c->in, &n, c->cancel, err);
    if (!line) {
        if (err && !*err)
            g_set_error(err, NNTP_ERROR, NNTP_ERROR_PROTOCOL, _("The "
                                                                "server "
                                                                "closed "
                                                                "the "
                                                                "connection"));
        return NULL;
    }
    if (n && line[n - 1] == '\r')
        line[--n] = '\0';
    if (len)
        *len = n;
    return line;
}

static gboolean
send_line(NntpConn *c, const char *line, GError **err)
{
    char    *l = g_strconcat(line, "\r\n", NULL);
    gboolean ok = g_output_stream_write_all(c->out, l, strlen(l), NULL, c->cancel, err) &&
                  g_output_stream_flush(c->out, c->cancel, err);
    memset(l, 0, strlen(l));   /* puede llevar la contraseña */
    g_free(l);
    return ok;
}

/* Lee una respuesta de estado: "NNN texto" */
static gboolean
read_status(NntpConn *c, int *code, char **text, GError **err)
{
    char *l = read_line(c, NULL, err);
    if (!l)
        return FALSE;
    if (strlen(l) < 3 || !g_ascii_isdigit(l[0]) || !g_ascii_isdigit(l[1]) ||
        !g_ascii_isdigit(l[2])) {
        g_set_error(err, NNTP_ERROR, NNTP_ERROR_PROTOCOL,
                    _("Invalid response from the server: %.80s"), l);
        g_free(l);
        return FALSE;
    }
    *code = atoi(l);
    if (text)
        *text = mime_to_utf8(l[3] ? l + 4 : "", -1, NULL);
    g_free(l);
    return TRUE;
}

static gboolean do_auth(NntpConn *c, GError **err);

/* Envía un comando y lee el estado. Si el servidor pide autenticarse
 * (480) y tenemos usuario, se autentica y lo repite una vez. */
static gboolean
command(NntpConn *c, int *code, char **text, GError **err, const char *fmt, ...)
{
    va_list  ap;
    char    *cmd;
    gboolean ok;

    va_start(ap, fmt);
    cmd = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    ok = send_line(c, cmd, err) && read_status(c, code, text, err);
    if (ok && *code == 480 && c->user && *c->user && !c->authed && !c->in_auth) {
        if (text) {
            g_free(*text);
            *text = NULL;
        }
        ok = do_auth(c, err) && send_line(c, cmd, err) && read_status(c, code, text, err);
    }
    g_free(cmd);
    return ok;
}

static void
server_error(GError **err, int code, const char *what, const char *text)
{
    g_set_error(err, NNTP_ERROR, code, "%s: %d %s", what, code, text ? text : "");
}

/* Bloque de varias líneas hasta ".", con el dot-stuffing deshecho */
static gboolean
read_multiline(NntpConn *c, NntpLineFunc each, gpointer user, GError **err)
{
    for (;;) {
        gsize n;
        char *l = read_line(c, &n, err);
        if (!l)
            return FALSE;
        if (n == 1 && l[0] == '.') {
            g_free(l);
            return TRUE;
        }
        if (each) {
            if (l[0] == '.')
                each(l + 1, n - 1, user);
            else
                each(l, n, user);
        }
        g_free(l);
    }
}

/* ====================================================================
 * TLS (igual que en PelicanMail)
 * ==================================================================== */

typedef struct {
    const char *trusted;
    char       *fpr;
    char       *info;
} CertCheck;

static char *
cert_fingerprint(GTlsCertificate *cert)
{
    GByteArray *der = NULL;
    char       *f;
    g_object_get(cert, "certificate", &der, NULL);
    if (!der)
        return NULL;
    f = g_compute_checksum_for_data(G_CHECKSUM_SHA256, der->data, der->len);
    g_byte_array_unref(der);
    return f;
}

static char *
cert_describe(GTlsCertificate *cert, GTlsCertificateFlags errors)
{
    GString *s = g_string_new(NULL);
    char    *subject = NULL, *issuer = NULL;

    /* subject-name/issuer-name existen desde GLib 2.70 */
    if (g_object_class_find_property(G_OBJECT_GET_CLASS(cert), "subject-name"))
        g_object_get(cert, "subject-name", &subject, "issuer-name", &issuer, NULL);
    if (subject)
        g_string_append_printf(s, _("Issued to: %s\n"), subject);
    if (issuer)
        g_string_append_printf(s, _("Issued by: %s\n"), issuer);
    if (errors & G_TLS_CERTIFICATE_UNKNOWN_CA)
        g_string_append(s, _("• It was not signed by any authority the "
                             "system trusts (self-signed?).\n"));
    if (errors & G_TLS_CERTIFICATE_BAD_IDENTITY)
        g_string_append(s, _("• It does not match the server name.\n"));
    if (errors & G_TLS_CERTIFICATE_NOT_ACTIVATED)
        g_string_append(s, _("• It is not valid yet (wrong system time?).\n"));
    if (errors & G_TLS_CERTIFICATE_EXPIRED)
        g_string_append(s, _("• It has expired.\n"));
    if (errors & G_TLS_CERTIFICATE_REVOKED)
        g_string_append(s, _("• It was revoked.\n"));
    if (errors & G_TLS_CERTIFICATE_INSECURE)
        g_string_append(s, _("• It uses an insecure algorithm.\n"));
    g_free(subject);
    g_free(issuer);
    return g_string_free(s, FALSE);
}

static gboolean
on_accept_cert(GTlsConnection *conn, GTlsCertificate *peer, GTlsCertificateFlags errors,
               CertCheck *cc)
{
    char *fpr = cert_fingerprint(peer);
    /* solo se llega acá si la verificación normal falló */
    if (fpr && cc->trusted && !g_ascii_strcasecmp(fpr, cc->trusted)) {
        g_free(fpr);
        return TRUE;     /* el usuario ya aceptó este certificado exacto */
    }
    g_free(cc->fpr);
    g_free(cc->info);
    cc->fpr = fpr;
    cc->info = cert_describe(peer, errors);
    return FALSE;
}

static void
set_streams(NntpConn *c, GIOStream *io)
{
    if (c->in)
        g_object_unref(c->in);
    c->io = io;
    c->in = g_data_input_stream_new(g_io_stream_get_input_stream(io));
    /* al pasar a TLS se descarta este lector: no debe cerrar el socket */
    g_filter_input_stream_set_close_base_stream(G_FILTER_INPUT_STREAM(c->in), FALSE);
    g_data_input_stream_set_newline_type(c->in, G_DATA_STREAM_NEWLINE_TYPE_LF);
    g_buffered_input_stream_set_buffer_size(G_BUFFERED_INPUT_STREAM(c->in), 32 * 1024);
    c->out = g_io_stream_get_output_stream(io);
}

static gboolean
start_tls(NntpConn *c, int port, const char *trusted, char **cert_fpr, char **cert_info,
          GError **err)
{
    GSocketConnectable *id = g_network_address_new(c->host, port);
    GIOStream          *tls;
    CertCheck           cc = { trusted, NULL, NULL };
    GError             *e = NULL;
    gboolean            ok;

    tls = g_tls_client_connection_new(G_IO_STREAM(c->sock), id, &e);
    g_object_unref(id);
    if (!tls) {
        g_set_error(err, NNTP_ERROR, NNTP_ERROR_PROTOCOL,
                    _("TLS not available (is glib-networking missing?): %s"), e->message);
        g_error_free(e);
        return FALSE;
    }
    g_signal_connect(tls, "accept-certificate", G_CALLBACK(on_accept_cert), &cc);
    ok = g_tls_connection_handshake(G_TLS_CONNECTION(tls), c->cancel, &e);
    g_signal_handlers_disconnect_by_data(tls, &cc);
    if (!ok) {
        if (cc.fpr) {
            g_set_error(err, NNTP_ERROR, NNTP_ERROR_CERT,
                        _("The certificate of %s is not trusted"), c->host);
            if (cert_fpr) *cert_fpr = g_strdup(cc.fpr);
            if (cert_info) *cert_info = g_strdup(cc.info);
        } else {
            g_propagate_prefixed_error(err, e, _("TLS error: "));
            e = NULL;
        }
        g_clear_error(&e);
        g_object_unref(tls);
        g_free(cc.fpr);
        g_free(cc.info);
        return FALSE;
    }
    g_free(cc.fpr);
    g_free(cc.info);
    set_streams(c, tls);
    return TRUE;
}

static void
conn_free(NntpConn *c)
{
    if (!c)
        return;
    if (c->in)
        g_object_unref(c->in);
    if (c->io && c->io != G_IO_STREAM(c->sock)) {
        g_io_stream_close(c->io, NULL, NULL);
        g_object_unref(c->io);
    }
    if (c->sock) {
        g_io_stream_close(G_IO_STREAM(c->sock), NULL, NULL);
        g_object_unref(c->sock);
    }
    if (c->cancel)
        g_object_unref(c->cancel);
    g_strfreev(c->caps);
    g_free(c->host);
    g_free(c->greeting);
    g_free(c->user);
    if (c->pass) {
        memset(c->pass, 0, strlen(c->pass));
        g_free(c->pass);
    }
    g_free(c);
}

static NntpConn *
open_socket(const char *host, int port, GCancellable *cancel, GError **err)
{
    NntpConn      *c = g_new0(NntpConn, 1);
    GSocketClient *client = g_socket_client_new();

    c->host = g_strdup(host);
    c->cancel = cancel ? g_object_ref(cancel) : NULL;
    g_socket_client_set_timeout(client, IO_TIMEOUT);
    c->sock = g_socket_client_connect_to_host(client, host, port, cancel, err);
    g_object_unref(client);
    if (!c->sock) {
        conn_free(c);
        return NULL;
    }
    set_streams(c, G_IO_STREAM(c->sock));
    return c;
}

static void
set_timeout(NntpConn *c, int secs)
{
    g_socket_set_timeout(g_socket_connection_get_socket(c->sock), secs);
}

/* ====================================================================
 * Conexión
 * ==================================================================== */

static void
cap_line(const char *line, gsize len, gpointer user)
{
    GPtrArray *v = user;
    char      *l = g_strstrip(g_strndup(line, len)), *sp;
    sp = strpbrk(l, " \t");
    if (sp)
        *sp = '\0';
    if (*l)
        g_ptr_array_add(v, g_ascii_strup(l, -1));
    g_free(l);
}

static gboolean
refresh_caps(NntpConn *c, GError **err)
{
    GPtrArray *v = g_ptr_array_new();
    int        code;
    char      *text = NULL;

    if (!send_line(c, "CAPABILITIES", err) || !read_status(c, &code, &text, err)) {
        g_ptr_array_free(v, TRUE);
        return FALSE;
    }
    g_free(text);
    if (code == 101 && !read_multiline(c, cap_line, v, err)) {
        g_ptr_array_free(v, TRUE);
        return FALSE;
    }
    g_ptr_array_add(v, NULL);
    g_strfreev(c->caps);
    c->caps = (char **) g_ptr_array_free(v, FALSE);
    return TRUE;
}

static gboolean
has_cap(NntpConn *c, const char *cap)
{
    return c->caps && g_strv_contains((const char * const *) c->caps, cap);
}

/* Lee el saludo: 200 (se puede publicar), 201 (solo lectura) */
static gboolean
read_greeting(NntpConn *c, GError **err)
{
    int   code;
    char *text = NULL;

    if (!read_status(c, &code, &text, err))
        return FALSE;
    if (code != 200 && code != 201) {
        g_set_error(err, NNTP_ERROR, code, _("The server is not answering: %d %s"), code, text);
        g_free(text);
        return FALSE;
    }
    c->posting = code == 200;
    g_free(c->greeting);
    c->greeting = text;
    return TRUE;
}

NntpConn *
nntp_connect(const char *host, int port, ServerSecurity sec, const char *trusted_fpr,
             GCancellable *cancel, char **cert_fpr, char **cert_info,
             ServerSecurity *used_sec, GError **err)
{
    NntpConn *c = open_socket(host, port, cancel, err);
    gboolean  greeted = FALSE;
    int       code;
    char     *text = NULL;

    if (!c)
        return NULL;

    if (sec == SEC_TLS) {
        GError *tls_err = NULL;
        if (!start_tls(c, port, trusted_fpr, cert_fpr, cert_info, &tls_err)) {
            if (tls_err->domain == NNTP_ERROR && tls_err->code == NNTP_ERROR_CERT) {
                g_propagate_error(err, tls_err);
                goto fail;
            }
            /* ¿El puerto habla NNTP sin cifrar (típico: 119 con TLS elegido
             * por error)? Entonces se sigue con STARTTLS, que también cifra:
             * nunca se cae a una conexión sin cifrar. */
            conn_free(c);
            c = open_socket(host, port, cancel, NULL);
            if (c) {
                set_timeout(c, 10);
                greeted = read_greeting(c, NULL);
                set_timeout(c, IO_TIMEOUT);
            }
            if (!greeted) {
                g_set_error(err, NNTP_ERROR, NNTP_ERROR_PROTOCOL,
                            _("TLS error on port %d: %s. Check that the "
                              "port and the security match (563 = TLS, 119 "
                              "= STARTTLS or unencrypted)."),
                            port, tls_err->message);
                g_error_free(tls_err);
                goto fail;
            }
            g_error_free(tls_err);
            sec = SEC_STARTTLS;
        }
    }

    if (!greeted && sec == SEC_STARTTLS) {
        /* Un puerto de TLS directo (563) no saluda: espera el handshake.
         * Si en 10 s no llega el saludo se reintenta con TLS. */
        GError *e = NULL;
        set_timeout(c, 10);
        greeted = read_greeting(c, &e);
        if (!greeted && g_error_matches(e, G_IO_ERROR, G_IO_ERROR_TIMED_OUT)) {
            g_clear_error(&e);
            conn_free(c);
            return nntp_connect(host, port, SEC_TLS, trusted_fpr, cancel, cert_fpr,
                                cert_info, used_sec, err);
        }
        if (!greeted) {
            g_propagate_error(err, e);
            goto fail;
        }
        set_timeout(c, IO_TIMEOUT);
    }
    if (!greeted && !read_greeting(c, err))
        goto fail;
    if (!refresh_caps(c, err))
        goto fail;

    if (sec == SEC_STARTTLS) {
        if (c->caps && c->caps[0] && !has_cap(c, "STARTTLS")) {
            g_set_error(err, NNTP_ERROR, NNTP_ERROR_NO_TLS,
                        _("The server offers no encryption on port %d "
                          "(neither direct TLS nor STARTTLS). Try TLS on "
                          "port 563, or choose “unencrypted” if the server "
                          "has no other option."), port);
            goto fail;
        }
        if (!command(c, &code, &text, err, "STARTTLS"))
            goto fail;
        if (code != 382) {
            g_set_error(err, NNTP_ERROR, NNTP_ERROR_NO_TLS,
                        _("The server rejected STARTTLS: %d %s"), code, text);
            goto fail;
        }
        g_free(text);
        text = NULL;
        if (!start_tls(c, port, trusted_fpr, cert_fpr, cert_info, err) ||
            !refresh_caps(c, err))     /* hay que volver a preguntar tras TLS */
            goto fail;
    }

    /* Servidores viejos (o sin CAPABILITIES) pueden necesitar MODE READER */
    if (!c->caps || !c->caps[0] || (has_cap(c, "MODE-READER") && !has_cap(c, "READER"))) {
        if (!command(c, &code, &text, err, "MODE READER"))
            goto fail;
        if (code == 200 || code == 201)
            c->posting = code == 200;
        g_free(text);
        text = NULL;
        if (has_cap(c, "MODE-READER"))
            refresh_caps(c, NULL);
    }
    if (used_sec)
        *used_sec = sec;
    return c;

fail:
    g_free(text);
    conn_free(c);
    return NULL;
}

static gboolean
do_auth(NntpConn *c, GError **err)
{
    int      code;
    char    *text = NULL, *cmd;
    gboolean ok;

    c->in_auth = TRUE;
    cmd = g_strdup_printf("AUTHINFO USER %s", c->user);
    ok = command(c, &code, &text, err, "%s", cmd);
    g_free(cmd);
    if (ok && code == 381) {
        g_free(text);
        text = NULL;
        cmd = g_strdup_printf("AUTHINFO PASS %s", c->pass ? c->pass : "");
        ok = send_line(c, cmd, err) && read_status(c, &code, &text, err);
        memset(cmd, 0, strlen(cmd));
        g_free(cmd);
    }
    c->in_auth = FALSE;
    if (!ok)
        return FALSE;
    if (code != 281) {
        if (code == 481 || code == 482 || code == 502 || code == 381)
            g_set_error(err, NNTP_ERROR, NNTP_ERROR_AUTH,
                        _("Wrong user name or password (%d %s)"), code, text);
        else if (code == 483)
            g_set_error(err, NNTP_ERROR, NNTP_ERROR_AUTH,
                        _("The server requires encryption to log in (%d %s)"), code, text);
        else
            g_set_error(err, NNTP_ERROR, code,
                        _("The server did not accept AUTHINFO: %d %s"), code, text);
        g_free(text);
        return FALSE;
    }
    g_free(text);
    c->authed = TRUE;
    /* las capacidades pueden cambiar al autenticarse (aparece POST) */
    refresh_caps(c, NULL);
    if (has_cap(c, "POST"))
        c->posting = TRUE;
    return TRUE;
}

gboolean
nntp_login(NntpConn *c, const char *user, const char *pass, GError **err)
{
    if (!user || !*user)
        return TRUE;
    g_free(c->user);
    if (c->pass) {
        memset(c->pass, 0, strlen(c->pass));
        g_free(c->pass);
    }
    c->user = g_strdup(user);
    c->pass = g_strdup(pass ? pass : "");
    return do_auth(c, err);
}

void
nntp_quit(NntpConn *c)
{
    if (!c)
        return;
    if (c->out) {
        set_timeout(c, 3);
        send_line(c, "QUIT", NULL);
    }
    conn_free(c);
}

gboolean    nntp_posting_allowed(NntpConn *c) { return c->posting; }
gboolean    nntp_authenticated(NntpConn *c)   { return c->authed; }
const char *nntp_greeting(NntpConn *c)        { return c->greeting ? c->greeting : ""; }
char      **nntp_capabilities(NntpConn *c)    { return c->caps; }

/* ====================================================================
 * Comandos
 * ==================================================================== */

void
nntp_active_free(NntpActive *a)
{
    if (a) {
        g_free(a->name);
        g_free(a);
    }
}

static void
active_line(const char *line, gsize len, gpointer user)
{
    char      **p;
    char       *l = g_strndup(line, len);
    GPtrArray  *v = user;
    int         n;

    p = g_strsplit_set(g_strstrip(l), " \t", -1);
    n = g_strv_length(p);
    if (n >= 3 && *p[0]) {
        NntpActive *a = g_new0(NntpActive, 1);
        a->name = mime_to_utf8(p[0], -1, NULL);
        a->high = g_ascii_strtoll(p[1], NULL, 10);
        a->low = g_ascii_strtoll(p[2], NULL, 10);
        a->status = n > 3 && p[3][0] ? p[3][0] : 'y';
        g_ptr_array_add(v, a);
    }
    g_strfreev(p);
    g_free(l);
}

GPtrArray *
nntp_list_active(NntpConn *c, GError **err)
{
    GPtrArray *v;
    int        code;
    char      *text = NULL;

    if (!command(c, &code, &text, err, "LIST ACTIVE"))
        return NULL;
    if (code == 500 || code == 501) {
        g_free(text);
        text = NULL;
        if (!command(c, &code, &text, err, "LIST"))
            return NULL;
    }
    if (code != 215) {
        server_error(err, code, _("Could not request the list of groups"), text);
        g_free(text);
        return NULL;
    }
    g_free(text);
    v = g_ptr_array_new_with_free_func((GDestroyNotify) nntp_active_free);
    if (!read_multiline(c, active_line, v, err)) {
        g_ptr_array_free(v, TRUE);
        return NULL;
    }
    return v;
}

static void
desc_line(const char *line, gsize len, gpointer user)
{
    char *l = g_strndup(line, len), *sp;
    g_strstrip(l);
    sp = strpbrk(l, " \t");
    if (sp && sp > l) {
        char *name = g_strndup(l, sp - l);
        char *d = g_strstrip(mime_decode_words(sp));
        g_hash_table_replace(user, name, d);
    }
    g_free(l);
}

GHashTable *
nntp_list_newsgroups(NntpConn *c, GError **err)
{
    GHashTable *h = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    int         code;
    char       *text = NULL;

    if (!command(c, &code, &text, err, "LIST NEWSGROUPS")) {
        g_hash_table_destroy(h);
        return NULL;
    }
    g_free(text);
    if (code == 215 && !read_multiline(c, desc_line, h, err)) {
        g_hash_table_destroy(h);
        return NULL;
    }
    return h;   /* sin descripciones si el servidor no las tiene */
}

gboolean
nntp_group(NntpConn *c, const char *group, gint64 *count, gint64 *low, gint64 *high,
           GError **err)
{
    int    code;
    char  *text = NULL;
    char **p;

    if (!command(c, &code, &text, err, "GROUP %s", group))
        return FALSE;
    if (code != 211) {
        if (code == 411)
            g_set_error(err, NNTP_ERROR, code, _("The group %s does not exist on the server"), group);
        else
            server_error(err, code, _("Could not open the group"), text);
        g_free(text);
        return FALSE;
    }
    p = g_strsplit(g_strstrip(text), " ", -1);
    if (count) *count = p[0] ? g_ascii_strtoll(p[0], NULL, 10) : 0;
    if (low)   *low   = p[0] && p[1] ? g_ascii_strtoll(p[1], NULL, 10) : 0;
    if (high)  *high  = p[0] && p[1] && p[2] ? g_ascii_strtoll(p[2], NULL, 10) : 0;
    g_strfreev(p);
    g_free(text);
    return TRUE;
}

gboolean
nntp_over(NntpConn *c, gint64 lo, gint64 hi, NntpLineFunc each, gpointer user,
          GError **err)
{
    gboolean use_over = has_cap(c, "OVER");
    int      code;
    char    *text = NULL;

    if (hi < lo)
        return TRUE;
    if (!command(c, &code, &text, err, "%s %" G_GINT64_FORMAT "-%" G_GINT64_FORMAT,
                 use_over ? "OVER" : "XOVER", lo, hi))
        return FALSE;
    if (use_over && (code == 500 || code == 501)) {
        g_free(text);
        text = NULL;
        if (!command(c, &code, &text, err, "XOVER %" G_GINT64_FORMAT "-%" G_GINT64_FORMAT,
                     lo, hi))
            return FALSE;
    }
    if (code == 420 || code == 423) {    /* no hay artículos en ese tramo */
        g_free(text);
        return TRUE;
    }
    if (code != 224) {
        server_error(err, code, _("Could not download the headers"), text);
        g_free(text);
        return FALSE;
    }
    g_free(text);
    return read_multiline(c, each, user, err);
}

static void
append_line(const char *line, gsize len, gpointer user)
{
    GString *s = user;
    g_string_append_len(s, line, len);
    g_string_append_c(s, '\n');
}

GBytes *
nntp_article(NntpConn *c, const char *id, GError **err)
{
    int      code;
    char    *text = NULL;
    GString *s;

    if (!command(c, &code, &text, err, "ARTICLE %s", id))
        return NULL;
    if (code != 220) {
        if (code == 430 || code == 423)
            g_set_error(err, NNTP_ERROR, code, _("The article is no longer on the server"));
        else
            server_error(err, code, _("Could not download the article"), text);
        g_free(text);
        return NULL;
    }
    g_free(text);
    s = g_string_sized_new(4096);
    if (!read_multiline(c, append_line, s, err)) {
        g_string_free(s, TRUE);
        return NULL;
    }
    return g_string_free_to_bytes(s);
}

gboolean
nntp_post(NntpConn *c, const char *raw, GError **err)
{
    int      code;
    char    *text = NULL;
    GString *s;
    char   **lines;
    int      i, n;
    gboolean ok;

    if (!command(c, &code, &text, err, "POST"))
        return FALSE;
    if (code != 340) {
        if (code == 440)
            g_set_error(err, NNTP_ERROR, code,
                        _("The server does not allow posting (%s)"), text);
        else
            server_error(err, code, _("The server did not accept POST"), text);
        g_free(text);
        return FALSE;
    }
    g_free(text);
    text = NULL;

    s = g_string_sized_new(strlen(raw) + 64);
    lines = g_strsplit(raw, "\n", -1);
    n = g_strv_length(lines);
    while (n > 0 && !*lines[n - 1])     /* sin líneas vacías al final */
        n--;
    for (i = 0; i < n; i++) {
        char *l = lines[i];
        gsize k = strlen(l);
        if (k && l[k - 1] == '\r')
            l[k - 1] = '\0';
        if (l[0] == '.')
            g_string_append_c(s, '.');   /* dot-stuffing */
        g_string_append(s, l);
        g_string_append(s, "\r\n");
    }
    g_strfreev(lines);
    g_string_append(s, ".\r\n");
    ok = g_output_stream_write_all(c->out, s->str, s->len, NULL, c->cancel, err) &&
         g_output_stream_flush(c->out, c->cancel, err) &&
         read_status(c, &code, &text, err);
    g_string_free(s, TRUE);
    if (!ok)
        return FALSE;
    if (code != 240) {
        server_error(err, code, _("The server rejected the article"), text);
        g_free(text);
        return FALSE;
    }
    g_free(text);
    return TRUE;
}
