/* http.c - cliente HTTP/1.1 mínimo sobre GIO
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <stdlib.h>
#include <string.h>
#include "http.h"
#include "otternews.h"
#include "i18n.h"

#define HTTP_TIMEOUT   30                 /* segundos */
#define MAX_REDIRECTS  5
#define MAX_BODY       (8 * 1024 * 1024)  /* un canal más grande no es un canal */

GQuark
http_error_quark(void)
{
    return g_quark_from_static_string("otternews-http");
}

void
http_response_free(HttpResponse *r)
{
    if (!r)
        return;
    if (r->body)
        g_bytes_unref(r->body);
    g_free(r->content_type);
    g_free(r->charset);
    g_free(r->etag);
    g_free(r->last_modified);
    g_free(r->final_url);
    g_free(r);
}

static char *
read_line(GDataInputStream *in, GCancellable *cancel, GError **err)
{
    gsize n = 0;
    char *l = g_data_input_stream_read_line(in, &n, cancel, err);
    if (!l) {
        if (err && !*err)
            g_set_error(err, HTTP_ERROR, 1, _("The server closed the connection"));
        return NULL;
    }
    if (n && l[n - 1] == '\r')
        l[n - 1] = '\0';
    return l;
}

static gboolean
read_exact(GInputStream *in, GByteArray *out, gsize n, GCancellable *cancel, GError **err)
{
    guint8 buf[16384];
    while (n > 0) {
        gssize r = g_input_stream_read(in, buf, MIN(n, sizeof buf), cancel, err);
        if (r < 0)
            return FALSE;
        if (r == 0) {
            g_set_error(err, HTTP_ERROR, 1, _("The response arrived truncated"));
            return FALSE;
        }
        g_byte_array_append(out, buf, r);
        n -= r;
        if (out->len > MAX_BODY) {
            g_set_error(err, HTTP_ERROR, 1, _("The response is too large"));
            return FALSE;
        }
    }
    return TRUE;
}

static GBytes *
gunzip(const guint8 *data, gsize len, GError **err)
{
    GZlibDecompressor *dec = g_zlib_decompressor_new(G_ZLIB_COMPRESSOR_FORMAT_GZIP);
    GInputStream      *mem = g_memory_input_stream_new_from_data(data, len, NULL);
    GInputStream      *conv = g_converter_input_stream_new(mem, G_CONVERTER(dec));
    GByteArray        *out = g_byte_array_new();
    guint8             buf[16384];
    gssize             r;

    while ((r = g_input_stream_read(conv, buf, sizeof buf, NULL, err)) > 0) {
        g_byte_array_append(out, buf, r);
        if (out->len > MAX_BODY) {
            g_set_error(err, HTTP_ERROR, 1, _("The response is too large"));
            r = -1;
            break;
        }
    }
    g_object_unref(conv);
    g_object_unref(mem);
    g_object_unref(dec);
    if (r < 0) {
        g_byte_array_free(out, TRUE);
        return NULL;
    }
    return g_byte_array_free_to_bytes(out);
}

/* Un pedido, sin seguir redirecciones. *location queda con el destino si
 * la respuesta es 3xx. */
static HttpResponse *
request(GUri *uri, const char *etag, const char *last_modified, GCancellable *cancel,
        char **location, GError **err)
{
    GSocketClient     *client = g_socket_client_new();
    GSocketConnection *conn;
    GDataInputStream  *in = NULL;
    GOutputStream     *out;
    HttpResponse      *r = NULL;
    const char        *scheme = g_uri_get_scheme(uri), *host = g_uri_get_host(uri);
    gboolean           https = !g_ascii_strcasecmp(scheme, "https");
    int                port = g_uri_get_port(uri);
    GString           *req;
    char              *line = NULL, *path, *enc = NULL, *te = NULL, *hosthdr;
    gint64             clen = -1;
    GByteArray        *body;
    int                status;

    if (port <= 0)
        port = https ? 443 : 80;
    g_socket_client_set_timeout(client, HTTP_TIMEOUT);
    g_socket_client_set_tls(client, https);   /* verifica el certificado y manda SNI */
    conn = g_socket_client_connect_to_host(client, host, port, cancel, err);
    g_object_unref(client);
    if (!conn)
        return NULL;

    path = g_strdup_printf("%s%s%s", *g_uri_get_path(uri) ? g_uri_get_path(uri) : "/",
                           g_uri_get_query(uri) ? "?" : "",
                           g_uri_get_query(uri) ? g_uri_get_query(uri) : "");
    hosthdr = (https && port == 443) || (!https && port == 80)
              ? g_strdup(host) : g_strdup_printf("%s:%d", host, port);
    req = g_string_new(NULL);
    g_string_append_printf(req,
        "GET %s HTTP/1.1\r\nHost: %s\r\n"
        "User-Agent: OtterNews/" OTTER_VERSION " (+https://github.com/asterismo/otternews)\r\n"
        "Accept: application/rss+xml, application/atom+xml, application/rdf+xml;q=0.9, "
        "application/xml;q=0.9, text/xml;q=0.9, text/html;q=0.5, */*;q=0.1\r\n"
        "Accept-Encoding: gzip\r\nConnection: close\r\n", path, hosthdr);
    if (etag && *etag)
        g_string_append_printf(req, "If-None-Match: %s\r\n", etag);
    if (last_modified && *last_modified)
        g_string_append_printf(req, "If-Modified-Since: %s\r\n", last_modified);
    g_string_append(req, "\r\n");
    g_free(path);
    g_free(hosthdr);

    out = g_io_stream_get_output_stream(G_IO_STREAM(conn));
    if (!g_output_stream_write_all(out, req->str, req->len, NULL, cancel, err))
        goto done;
    in = g_data_input_stream_new(g_io_stream_get_input_stream(G_IO_STREAM(conn)));
    g_data_input_stream_set_newline_type(in, G_DATA_STREAM_NEWLINE_TYPE_LF);

    /* "HTTP/1.1 200 OK" */
    if (!(line = read_line(in, cancel, err)))
        goto done;
    if (!g_str_has_prefix(line, "HTTP/") || !strchr(line, ' ')) {
        g_set_error(err, HTTP_ERROR, 1, _("Response that is not HTTP: %.60s"), line);
        goto done;
    }
    status = atoi(strchr(line, ' ') + 1);
    r = g_new0(HttpResponse, 1);
    r->status = status;
    g_free(line);

    for (;;) {             /* encabezados */
        char *colon, *v;
        if (!(line = read_line(in, cancel, err))) {
            http_response_free(r);
            r = NULL;
            goto done;
        }
        if (!*line) {
            g_free(line);
            line = NULL;
            break;
        }
        colon = strchr(line, ':');
        if (colon) {
            *colon = '\0';
            v = g_strstrip(colon + 1);
            if (!g_ascii_strcasecmp(line, "Content-Length"))
                clen = g_ascii_strtoll(v, NULL, 10);
            else if (!g_ascii_strcasecmp(line, "Transfer-Encoding"))
                te = g_ascii_strdown(v, -1);
            else if (!g_ascii_strcasecmp(line, "Content-Encoding"))
                enc = g_ascii_strdown(v, -1);
            else if (!g_ascii_strcasecmp(line, "ETag"))
                r->etag = g_strdup(v);
            else if (!g_ascii_strcasecmp(line, "Last-Modified"))
                r->last_modified = g_strdup(v);
            else if (!g_ascii_strcasecmp(line, "Location") && location)
                *location = g_strdup(v);
            else if (!g_ascii_strcasecmp(line, "Content-Type")) {
                char *semi = strchr(v, ';'), *cs = semi ? strstr(semi, "charset=") : NULL;
                r->content_type = g_ascii_strdown(v, semi ? semi - v : -1);
                g_strstrip(r->content_type);
                if (cs) {
                    r->charset = g_strdup(cs + 8);
                    g_strdelimit(r->charset, "\"';", ' ');
                    g_strstrip(r->charset);
                }
            }
        }
        g_free(line);
        line = NULL;
    }

    if (status == 304 || (status >= 300 && status < 400) || status == 204)
        goto done;         /* sin cuerpo que nos interese */

    body = g_byte_array_new();
    if (te && strstr(te, "chunked")) {
        for (;;) {
            char  *sz = read_line(in, cancel, err);
            gint64 n;
            if (!sz)
                break;
            n = g_ascii_strtoll(sz, NULL, 16);
            g_free(sz);
            if (n <= 0) {      /* último trozo: se ignoran los «trailers» */
                char *t;
                while ((t = read_line(in, cancel, NULL)) && *t)
                    g_free(t);
                g_free(t);
                break;
            }
            if (!read_exact(G_INPUT_STREAM(in), body, n, cancel, err))
                break;
            g_free(read_line(in, cancel, NULL));   /* el \r\n después del trozo */
        }
    } else if (clen >= 0) {
        if (clen > MAX_BODY)
            g_set_error(err, HTTP_ERROR, 1, _("The response is too large"));
        else
            read_exact(G_INPUT_STREAM(in), body, clen, cancel, err);
    } else {
        guint8 buf[16384];
        gssize n;
        while ((n = g_input_stream_read(G_INPUT_STREAM(in), buf, sizeof buf, cancel, err)) > 0) {
            g_byte_array_append(body, buf, n);
            if (body->len > MAX_BODY) {
                g_set_error(err, HTTP_ERROR, 1, _("The response is too large"));
                break;
            }
        }
    }
    if (err && *err) {
        g_byte_array_free(body, TRUE);
        http_response_free(r);
        r = NULL;
        goto done;
    }
    if (enc && (!strcmp(enc, "gzip") || !strcmp(enc, "x-gzip"))) {
        r->body = gunzip(body->data, body->len, err);
        g_byte_array_free(body, TRUE);
        if (!r->body) {
            http_response_free(r);
            r = NULL;
        }
    } else {
        r->body = g_byte_array_free_to_bytes(body);
    }

done:
    g_free(line);
    g_free(te);
    g_free(enc);
    g_string_free(req, TRUE);
    if (in)
        g_object_unref(in);
    g_io_stream_close(G_IO_STREAM(conn), NULL, NULL);
    g_object_unref(conn);
    return r;
}

HttpResponse *
http_get(const char *url, const char *etag, const char *last_modified, GCancellable *cancel,
         GError **err)
{
    char *cur = g_strstrip(g_strdup(url));
    int   hops;

    for (hops = 0; hops <= MAX_REDIRECTS; hops++) {
        GUri         *uri = g_uri_parse(cur, G_URI_FLAGS_ENCODED | G_URI_FLAGS_PARSE_RELAXED,
                                        NULL);
        HttpResponse *r;
        char         *loc = NULL;

        if (!uri || !g_uri_get_host(uri) || !*g_uri_get_host(uri) ||
            (g_ascii_strcasecmp(g_uri_get_scheme(uri), "http") != 0 &&
             g_ascii_strcasecmp(g_uri_get_scheme(uri), "https") != 0)) {
            g_set_error(err, HTTP_ERROR, 1, _("Invalid address: %s (it "
                                              "must start with http:// or "
                                              "https://)"), cur);
            if (uri)
                g_uri_unref(uri);
            g_free(cur);
            return NULL;
        }
        r = request(uri, hops ? NULL : etag, hops ? NULL : last_modified, cancel, &loc, err);
        if (!r && err && *err && (*err)->domain != HTTP_ERROR) {
            /* los mensajes de GIO vienen en el idioma del sistema; se aclara de qué se trata */
            if ((*err)->domain == G_TLS_ERROR)
                g_prefix_error(err, _("Could not open the encrypted connection to %s: "),
                               g_uri_get_host(uri));
            else
                g_prefix_error(err, _("Could not connect to %s: "), g_uri_get_host(uri));
        }
        g_uri_unref(uri);
        if (!r) {
            g_free(loc);
            g_free(cur);
            return NULL;
        }
        if (r->status >= 300 && r->status < 400 && r->status != 304 && loc) {
            char *next = g_uri_resolve_relative(cur, loc, G_URI_FLAGS_ENCODED, NULL);
            http_response_free(r);
            g_free(loc);
            g_free(cur);
            if (!next) {
                g_set_error(err, HTTP_ERROR, 1, _("Invalid redirection"));
                return NULL;
            }
            cur = next;
            continue;
        }
        g_free(loc);
        if (r->status != 200 && r->status != 304) {
            g_set_error(err, HTTP_ERROR, r->status, _("The server answered %d%s"), r->status,
                        r->status == 404 ? _(" (that address does not exist)")
                        : r->status == 403 ? _(" (access forbidden)")
                        : r->status >= 500 ? _(" (server error)") : "");
            http_response_free(r);
            g_free(cur);
            return NULL;
        }
        r->final_url = cur;
        return r;
    }
    g_set_error(err, HTTP_ERROR, 1, _("Too many redirections"));
    g_free(cur);
    return NULL;
}
