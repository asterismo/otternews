/* fake-nntpd.c - servidor NNTP de juguete para probar OtterNews sin red
 *
 *   make test-server            (sin cifrar)
 *   make test-server-tls        (además STARTTLS y TLS directo, con un
 *                                certificado autofirmado hecho con openssl)
 *   tests/fake-nntpd [-p PUERTO] [-a usuario:contraseña]
 *                    [-t cert.pem [-s PUERTO_TLS]]
 *
 * Escucha en 127.0.0.1 (por defecto en el puerto 11119, sin cifrar). Con
 * -t (un PEM con certificado y clave) ofrece STARTTLS en ese puerto y TLS
 * directo en otro (11563 por defecto). Trae
 * unos grupos de ejemplo y temas en castellano: respuestas anidadas,
 * citas, firmas, quoted-printable, base64, format=flowed y un adjunto.
 * Lo que se publica queda en memoria mientras corre.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <gio/gio.h>
#include "../src/mime.h"

typedef struct {
    gint64  number;
    char   *raw;      /* con \n */
    char   *msgid;
} Art;

typedef struct {
    const char *name, *desc;
    char        status;
    GPtrArray  *arts;   /* Art* */
    gint64      next;
} Grp;

static GPtrArray       *groups;
static GMutex           lock;
static GTlsCertificate *tls_cert;
static GObject         *tls_marker;   /* marca el puerto de TLS directo */
static char      *auth_user, *auth_pass;
static int        msg_counter = 1;

static Grp *
find_group(const char *name)
{
    guint i;
    for (i = 0; i < groups->len; i++)
        if (!g_ascii_strcasecmp(((Grp *) groups->pdata[i])->name, name))
            return groups->pdata[i];
    return NULL;
}

static Art *
find_art(Grp *g, const char *id, gint64 num)
{
    guint i;
    for (i = 0; g && i < g->arts->len; i++) {
        Art *a = g->arts->pdata[i];
        if ((id && !strcmp(a->msgid, id)) || (!id && a->number == num))
            return a;
    }
    return NULL;
}

static void
add_art(Grp *g, const char *raw)
{
    Art     *a = g_new0(Art, 1);
    Article *p = article_parse(raw, strlen(raw));
    const char *id = article_header(p, "Message-ID");

    a->number = g->next++;
    if (id) {
        a->raw = g_strdup(raw);
        a->msgid = g_strdup(id);
    } else {
        a->msgid = g_strdup_printf("<%d.%d@nutria.test>", msg_counter++, g_random_int_range(1000, 9999));
        a->raw = g_strdup_printf("Message-ID: %s\nPath: nutria.test!no-cache\n%s", a->msgid, raw);
    }
    g_ptr_array_add(g->arts, a);
    article_free(p);
}

/* Fecha relativa a ahora (horas atrás), en formato de encabezado */
static char *
ago(double hours)
{
    return mime_format_date(g_get_real_time() / G_USEC_PER_SEC - (gint64) (hours * 3600));
}

static void
art(Grp *g, const char *id, const char *refs, const char *from, const char *subject,
    double hours, const char *extra, const char *body)
{
    char *d = ago(hours);
    char *raw = g_strdup_printf("Message-ID: %s\nFrom: %s\nNewsgroups: %s\nSubject: %s\n"
                                "Date: %s\n%s%s%s%s\n%s\n",
                                id, from, g->name, subject, d,
                                refs ? "References: " : "", refs ? refs : "", refs ? "\n" : "",
                                extra ? extra : "Content-Type: text/plain; charset=UTF-8\n",
                                body);
    add_art(g, raw);
    g_free(raw);
    g_free(d);
}

static int      article_delay;    /* -d: milisegundos por ARTICLE */
static gboolean some_gone;        /* -g: algunos encabezados sin artículo (430) */

static Grp *
new_group(const char *name, const char *desc, char status)
{
    Grp *g = g_new0(Grp, 1);
    g->name = name;
    g->desc = desc;
    g->status = status;
    g->arts = g_ptr_array_new();
    g->next = 1;
    g_ptr_array_add(groups, g);
    return g;
}

static void
make_samples(void)
{
    Grp *g;
    int  i;

    groups = g_ptr_array_new();

    g = new_group("tilde.astronomia", "Observación, telescopios y cielo austral", 'y');
    art(g, "<luna1@nutria.test>", NULL, "Ana Pérez <ana@nutria.test>",
        "Ocultación de Spica esta semana", 50, NULL,
        "¿Alguien va a intentar la ocultación de Spica por la Luna?\n\n"
        "Desde Montevideo la inmersión es por el limbo oscuro, a eso de las 21:40.\n"
        "Pienso usar el refractor de 80 mm y cronometrar con NTP.\n\n-- \nAna\n"
        "Cielos oscuros desde El Pinar");
    art(g, "<luna2@nutria.test>", "<luna1@nutria.test>", "beto@nutria.test (Beto)",
        "Re: Ocultación de Spica esta semana", 47, NULL,
        "Ana Pérez escribió:\n> ¿Alguien va a intentar la ocultación de Spica por la Luna?\n\n"
        "Yo sí, con el ETX90. ¿Qué cámara vas a usar?");
    art(g, "<luna3@nutria.test>", "<luna1@nutria.test> <luna2@nutria.test>",
        "Ana Pérez <ana@nutria.test>", "Re: Ocultación de Spica esta semana", 45, NULL,
        "Beto escribió:\n> Yo sí, con el ETX90. ¿Qué cámara vas a usar?\n\n"
        "Una SV205 a 30 cuadros por segundo. El píxel es de 1,45 µm, así que\n"
        "a f/15 queda bien muestreado.\n\n-- \nAna\nCielos oscuros desde El Pinar");
    art(g, "<luna4@nutria.test>", "<luna1@nutria.test>", "Carla <carla@nutria.test>",
        "Re: Ocultación de Spica esta semana", 30, NULL,
        "Ana Pérez escribió:\n"
        "> ¿Alguien va a intentar la ocultación de Spica por la Luna?\n>\n"
        "> Desde Montevideo la inmersión es por el limbo oscuro, a eso de las 21:40.\n"
        "> Pienso usar el refractor de 80 mm y cronometrar con NTP.\n"
        "> Beto escribió:\n>> Una cita de una cita, para ver los niveles.\n>\n"
        "> Y otra línea más de la cita, que ya es larga.\n\n"
        "¡Desde Rocha también! Pronostican cielo despejado. Mando el registro\n"
        "después de la observación.");
    art(g, "<dobles1@nutria.test>", NULL, "=?UTF-8?Q?Mart=C3=ADn_Su=C3=A1rez?= <martin@nutria.test>",
        "=?UTF-8?B?wr9RdcOpIGRvYmxlcyBtaXJhbiBlc3RhIHRlbXBvcmFkYT8=?=", 20,
        "Content-Type: text/plain; charset=ISO-8859-1\nContent-Transfer-Encoding: quoted-printable\n",
        "Para el oto=F1o: Alfa Centauri, Gamma Virginis y la doble de Acrux.\n"
        "=BFAlguna m=E1s que valga la pena con 80 mm?");
    art(g, "<dobles2@nutria.test>", "<dobles1@nutria.test>", "Ana Pérez <ana@nutria.test>",
        "Re: ¿Qué dobles miran esta temporada?", 12,
        "Content-Type: text/plain; charset=UTF-8; format=flowed\n",
        "Martín Suárez escribió:\n> Para el otoño: Alfa Centauri, Gamma Virginis y la doble \n"
        "> de Acrux.\n\nAgregale Dunlop 42 y h4128; con buen seeing se separan sin \n"
        "problema a 150 aumentos, aunque conviene esperar a que estén \nbien altas.\n");
    art(g, "<dobles3@nutria.test>", "<dobles1@nutria.test> <dobles2@nutria.test>",
        "Beto <beto@nutria.test>", "Re: ¿Qué dobles miran esta temporada?", 3,
        "MIME-Version: 1.0\nContent-Type: multipart/mixed; boundary=\"frontera\"\n",
        "--frontera\nContent-Type: text/plain; charset=UTF-8\n"
        "Content-Transfer-Encoding: base64\n\n"
        "QWPDoSB2YSB1biBkaWJ1am8gZGUgQWNydXggaGVjaG8gYWwgb2N1bGFyLg==\n"
        "--frontera\nContent-Type: image/png; name=\"acrux.png\"\n"
        "Content-Transfer-Encoding: base64\n\niVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg==\n"
        "--frontera--");
    art(g, "<perdida@nutria.test>", NULL, "Dani <dani@nutria.test>",
        "Re: Ocultación de Spica esta semana", 10, NULL,
        "Este mensaje perdió las referencias, pero tiene que aparecer en el mismo tema.");

    g = new_group("tilde.programacion", "C, GTK y otras herramientas", 'y');
    art(g, "<c1@nutria.test>", NULL, "Beto <beto@nutria.test>", "GTK+ 2 en 2026", 80, NULL,
        "¿Todavía programan con GTK+ 2? En Slackware 15 viene completo y anda\n"
        "rapidísimo en máquinas viejas.");
    for (i = 0; i < 6; i++) {
        char id[64], ref[256], subj[64], body[256];
        g_snprintf(id, sizeof id, "<c%d@nutria.test>", i + 2);
        g_snprintf(ref, sizeof ref, "<c1@nutria.test>%s%s", i ? " " : "",
                   i ? "<c2@nutria.test>" : "");
        g_snprintf(subj, sizeof subj, "Re: GTK+ 2 en 2026");
        g_snprintf(body, sizeof body, "Respuesta número %d al tema de GTK2.\n\n> cita\n\nFin.", i + 1);
        art(g, id, ref, i % 2 ? "Ana Pérez <ana@nutria.test>" : "Carla <carla@nutria.test>",
            subj, 70 - i * 8, NULL, body);
    }
    for (i = 0; i < 40; i++) {
        char id[64], subj[64], body[128];
        g_snprintf(id, sizeof id, "<t%d@nutria.test>", i);
        g_snprintf(subj, sizeof subj, "Tema de prueba %d", i + 1);
        g_snprintf(body, sizeof body, "Cuerpo del tema %d.", i + 1);
        art(g, id, NULL, "Robot <robot@nutria.test>", subj, 200 + i, NULL, body);
    }

    new_group("tilde.anuncios", "Anuncios de la comunidad (moderado)", 'm');
    g = new_group("tilde.solo-lectura", "Grupo de solo lectura", 'n');
    art(g, "<ro1@nutria.test>", NULL, "Admin <admin@nutria.test>", "Bienvenida", 500, NULL,
        "Este grupo es de solo lectura.");
    for (i = 0; i < 30; i++) {
        char name[64];
        g_snprintf(name, sizeof name, "tilde.grupo%02d", i);
        new_group(g_strdup(name), "Grupo de relleno para probar la lista", 'y');
    }
}

/* ====================================================================
 * Protocolo
 * ==================================================================== */

typedef struct {
    GDataInputStream *in;
    GOutputStream    *out;
    GIOStream        *tls;
    Grp              *cur;
    gboolean          authed;
    char             *user;
} Sess;

static void
say(Sess *s, const char *fmt, ...)
{
    va_list ap;
    char   *l;
    va_start(ap, fmt);
    l = g_strdup_vprintf(fmt, ap);
    va_end(ap);
    g_output_stream_write_all(s->out, l, strlen(l), NULL, NULL, NULL);
    g_output_stream_write_all(s->out, "\r\n", 2, NULL, NULL, NULL);
    g_free(l);
}

static void
send_block(Sess *s, const char *text)
{
    char **lines = g_strsplit(text, "\n", -1);
    int    i, n = g_strv_length(lines);
    if (n && !*lines[n - 1])
        n--;
    for (i = 0; i < n; i++)
        say(s, "%s%s", lines[i][0] == '.' ? "." : "", lines[i]);
    say(s, ".");
    g_strfreev(lines);
}

static char *
over_line(Art *a)
{
    Article    *p = article_parse(a->raw, strlen(a->raw));
    const char *refs = article_header(p, "References");
    char       *r, *refs1 = g_strdup(refs ? refs : "");
    int         lines = 0;
    const char *q;
    for (q = p->body; *q; q++)
        if (*q == '\n')
            lines++;
    g_strdelimit(refs1, "\t\n", ' ');
    r = g_strdup_printf("%" G_GINT64_FORMAT "\t%s\t%s\t%s\t%s\t%s\t%zu\t%d",
                        a->number,
                        article_header(p, "Subject") ? article_header(p, "Subject") : "",
                        article_header(p, "From") ? article_header(p, "From") : "",
                        article_header(p, "Date") ? article_header(p, "Date") : "",
                        a->msgid, refs1, strlen(a->raw), lines + 1);
    g_free(refs1);
    article_free(p);
    return r;
}

static gboolean
need_auth(Sess *s)
{
    if (auth_user && !s->authed) {
        say(s, "480 Authentication required");
        return TRUE;
    }
    return FALSE;
}

static void
do_post(Sess *s)
{
    GString *raw = g_string_new(NULL);
    Article *p;
    char   **ng;
    int      i, posted = 0;

    say(s, "340 Send article");
    for (;;) {
        gsize n;
        char *l = g_data_input_stream_read_line(s->in, &n, NULL, NULL);
        if (!l)
            return;
        if (n && l[n - 1] == '\r')
            l[--n] = '\0';
        if (!strcmp(l, ".")) {
            g_free(l);
            break;
        }
        g_string_append(raw, l[0] == '.' ? l + 1 : l);
        g_string_append_c(raw, '\n');
        g_free(l);
    }
    p = article_parse(raw->str, raw->len);
    if (!article_header(p, "Newsgroups") || !article_header(p, "From") ||
        !article_header(p, "Subject")) {
        say(s, "441 Missing required header");
        goto out;
    }
    ng = g_strsplit(article_header(p, "Newsgroups"), ",", -1);
    g_mutex_lock(&lock);
    for (i = 0; ng[i]; i++) {
        Grp *g = find_group(g_strstrip(ng[i]));
        if (g && g->status != 'n') {
            add_art(g, raw->str);
            posted++;
        }
    }
    g_mutex_unlock(&lock);
    g_strfreev(ng);
    if (posted)
        say(s, "240 Article received OK");
    else
        say(s, "441 No valid newsgroups");
out:
    article_free(p);
    g_string_free(raw, TRUE);
}

static void
set_streams(Sess *s, GIOStream *io)
{
    if (s->in)
        g_object_unref(s->in);
    s->in = g_data_input_stream_new(g_io_stream_get_input_stream(io));
    g_filter_input_stream_set_close_base_stream(G_FILTER_INPUT_STREAM(s->in), FALSE);
    g_data_input_stream_set_newline_type(s->in, G_DATA_STREAM_NEWLINE_TYPE_LF);
    s->out = g_io_stream_get_output_stream(io);
}

static gboolean
start_tls(Sess *s, GSocketConnection *conn)
{
    GError    *err = NULL;
    GIOStream *tls = g_tls_server_connection_new(G_IO_STREAM(conn), tls_cert, &err);
    if (!tls || !g_tls_connection_handshake(G_TLS_CONNECTION(tls), NULL, &err)) {
        g_print("! TLS: %s\n", err ? err->message : "?");
        g_clear_error(&err);
        if (tls)
            g_object_unref(tls);
        return FALSE;
    }
    s->tls = tls;
    set_streams(s, tls);
    g_print("* sesión cifrada con TLS\n");
    return TRUE;
}

static gboolean
on_incoming(GThreadedSocketService *svc, GSocketConnection *conn, GObject *src, gpointer d)
{
    Sess s = { 0 };

    if (src && src == tls_marker) {      /* TLS directo: primero el handshake */
        if (!start_tls(&s, conn))
            return TRUE;
    } else {
        set_streams(&s, G_IO_STREAM(conn));
    }
    say(&s, "200 nutria.test NNTP de juguete listo (se puede publicar)");

    for (;;) {
        gsize  n;
        char  *l = g_data_input_stream_read_line(s.in, &n, NULL, NULL), **w, *cmd;
        if (!l)
            break;
        if (n && l[n - 1] == '\r')
            l[--n] = '\0';
        w = g_strsplit(l, " ", 3);
        cmd = g_ascii_strup(w[0] ? w[0] : "", -1);
        g_print("< %s\n", g_str_has_prefix(cmd, "AUTHINFO") && w[1] &&
                          !g_ascii_strcasecmp(w[1], "PASS") ? "AUTHINFO PASS ****" : l);

        if (!strcmp(cmd, "QUIT")) {
            say(&s, "205 Chau");
            g_strfreev(w); g_free(cmd); g_free(l);
            break;
        } else if (!strcmp(cmd, "CAPABILITIES")) {
            say(&s, "101 Capability list:");
            say(&s, "VERSION 2");
            say(&s, "READER");
            say(&s, "POST");
            say(&s, "OVER");
            say(&s, "LIST ACTIVE NEWSGROUPS");
            if (tls_cert && !s.tls)
                say(&s, "STARTTLS");
            if (auth_user && !s.authed)
                say(&s, "AUTHINFO USER");
            say(&s, ".");
        } else if (!strcmp(cmd, "STARTTLS")) {
            if (!tls_cert || s.tls) {
                say(&s, "502 Command unavailable");
            } else {
                say(&s, "382 Continue with TLS negotiation");
                if (!start_tls(&s, conn)) {
                    g_strfreev(w); g_free(cmd); g_free(l);
                    break;
                }
            }
        } else if (!strcmp(cmd, "MODE")) {
            say(&s, "200 Posting allowed");
        } else if (!strcmp(cmd, "AUTHINFO") && w[1] && !g_ascii_strcasecmp(w[1], "USER")) {
            g_free(s.user);
            s.user = g_strdup(w[2] ? w[2] : "");
            say(&s, "381 Password required");
        } else if (!strcmp(cmd, "AUTHINFO") && w[1] && !g_ascii_strcasecmp(w[1], "PASS")) {
            if (auth_user && !g_strcmp0(s.user, auth_user) && !g_strcmp0(w[2], auth_pass)) {
                s.authed = TRUE;
                say(&s, "281 Authentication accepted");
            } else {
                say(&s, "481 Authentication failed");
            }
        } else if (need_auth(&s)) {
            /* ya respondió 480 */
        } else if (!strcmp(cmd, "LIST")) {
            char *what = w[1] ? g_ascii_strup(w[1], -1) : g_strdup("ACTIVE");
            guint i;
            if (!strcmp(what, "ACTIVE")) {
                say(&s, "215 list of newsgroups follows");
                g_mutex_lock(&lock);
                for (i = 0; i < groups->len; i++) {
                    Grp *g = groups->pdata[i];
                    gint64 lo = g->arts->len ? ((Art *) g->arts->pdata[0])->number : 1;
                    say(&s, "%s %" G_GINT64_FORMAT " %" G_GINT64_FORMAT " %c", g->name,
                        g->next - 1, lo, g->status);
                }
                g_mutex_unlock(&lock);
                say(&s, ".");
            } else if (!strcmp(what, "NEWSGROUPS")) {
                say(&s, "215 descriptions follow");
                for (i = 0; i < groups->len; i++) {
                    Grp *g = groups->pdata[i];
                    say(&s, "%s\t%s", g->name, g->desc);
                }
                say(&s, ".");
            } else {
                say(&s, "501 Unknown LIST keyword");
            }
            g_free(what);
        } else if (!strcmp(cmd, "GROUP")) {
            Grp *g;
            g_mutex_lock(&lock);
            g = w[1] ? find_group(w[1]) : NULL;
            if (!g) {
                say(&s, "411 No such newsgroup");
            } else {
                gint64 lo = g->arts->len ? ((Art *) g->arts->pdata[0])->number : 1;
                s.cur = g;
                say(&s, "211 %u %" G_GINT64_FORMAT " %" G_GINT64_FORMAT " %s",
                    g->arts->len, lo, g->next - 1, g->name);
            }
            g_mutex_unlock(&lock);
        } else if (!strcmp(cmd, "OVER") || !strcmp(cmd, "XOVER")) {
            gint64 lo = 0, hi = 0;
            guint  i;
            if (!s.cur) {
                say(&s, "412 No newsgroup selected");
            } else {
                char *dash = w[1] ? strchr(w[1], '-') : NULL;
                lo = w[1] ? g_ascii_strtoll(w[1], NULL, 10) : 0;
                hi = dash ? (dash[1] ? g_ascii_strtoll(dash + 1, NULL, 10) : G_MAXINT64) : lo;
                say(&s, "224 Overview information follows");
                g_mutex_lock(&lock);
                for (i = 0; i < s.cur->arts->len; i++) {
                    Art *a = s.cur->arts->pdata[i];
                    if (a->number >= lo && a->number <= hi) {
                        char *ol = over_line(a);
                        say(&s, "%s", ol);
                        g_free(ol);
                    }
                }
                g_mutex_unlock(&lock);
                say(&s, ".");
            }
        } else if (!strcmp(cmd, "ARTICLE")) {
            Art  *a = NULL;
            guint i;
            if (article_delay)
                g_usleep(article_delay * 1000);
            g_mutex_lock(&lock);
            if (w[1] && w[1][0] == '<') {
                for (i = 0; i < groups->len && !a; i++)
                    a = find_art(groups->pdata[i], w[1], 0);
            } else if (w[1] && s.cur) {
                a = find_art(s.cur, NULL, g_ascii_strtoll(w[1], NULL, 10));
            }
            /* -g: los temas de prueba 1x expiraron, pero su encabezado sigue */
            if (a && some_gone && g_str_has_prefix(a->msgid, "<t1"))
                a = NULL;
            if (!a) {
                say(&s, w[1] && w[1][0] == '<' ? "430 No such article" : "423 No such article number");
            } else {
                say(&s, "220 %" G_GINT64_FORMAT " %s", a->number, a->msgid);
                send_block(&s, a->raw);
            }
            g_mutex_unlock(&lock);
        } else if (!strcmp(cmd, "POST")) {
            do_post(&s);
        } else if (!strcmp(cmd, "DATE")) {
            GDateTime *dt = g_date_time_new_now_utc();
            char      *f = g_date_time_format(dt, "111 %Y%m%d%H%M%S");
            say(&s, "%s", f);
            g_free(f);
            g_date_time_unref(dt);
        } else {
            say(&s, "500 Unknown command");
        }
        g_strfreev(w);
        g_free(cmd);
        g_free(l);
    }
    g_free(s.user);
    g_object_unref(s.in);
    if (s.tls) {
        g_io_stream_close(s.tls, NULL, NULL);
        g_object_unref(s.tls);
    }
    return TRUE;
}

static void
listen_on(GSocketService *svc, int port, GObject *marker)
{
    GInetAddress   *lo = g_inet_address_new_loopback(G_SOCKET_FAMILY_IPV4);
    GSocketAddress *sa = g_inet_socket_address_new(lo, port);
    GError         *err = NULL;
    if (!g_socket_listener_add_address(G_SOCKET_LISTENER(svc), sa, G_SOCKET_TYPE_STREAM,
                                       G_SOCKET_PROTOCOL_TCP, marker, NULL, &err)) {
        fprintf(stderr, "No se pudo escuchar en el puerto %d: %s\n", port, err->message);
        exit(1);
    }
    g_object_unref(sa);
    g_object_unref(lo);
}

int
main(int argc, char **argv)
{
    GSocketService *svc;
    GMainLoop      *loop;
    GError         *err = NULL;
    int             port = 11119, tls_port = 11563, i;
    const char     *cert = NULL;

    for (i = 1; i < argc; i++) {
        if (!strcmp(argv[i], "-p") && i + 1 < argc) {
            port = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-a") && i + 1 < argc) {
            char *c = strchr(argv[++i], ':');
            if (!c) {
                fprintf(stderr, "-a usuario:contraseña\n");
                return 1;
            }
            auth_user = g_strndup(argv[i], c - argv[i]);
            auth_pass = g_strdup(c + 1);
        } else if (!strcmp(argv[i], "-t") && i + 1 < argc) {
            cert = argv[++i];
        } else if (!strcmp(argv[i], "-s") && i + 1 < argc) {
            tls_port = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-d") && i + 1 < argc) {
            article_delay = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-g")) {
            some_gone = TRUE;
        } else {
            fprintf(stderr, "Uso: %s [-p PUERTO] [-a usuario:contraseña] "
                            "[-t cert.pem [-s PUERTO_TLS]] [-d MS] [-g]\n"
                            "  -d MS  demora cada ARTICLE (para ver el progreso)\n"
                            "  -g     algunos artículos «expiraron» (430)\n", argv[0]);
            return 1;
        }
    }
    if (cert) {
        tls_cert = g_tls_certificate_new_from_file(cert, &err);
        if (!tls_cert) {
            fprintf(stderr, "No se pudo leer %s: %s\n", cert, err->message);
            return 1;
        }
    }
    make_samples();
    svc = g_threaded_socket_service_new(8);
    listen_on(svc, port, NULL);
    if (tls_cert) {
        tls_marker = g_object_new(G_TYPE_OBJECT, NULL);
        listen_on(svc, tls_port, tls_marker);
    }
    g_signal_connect(svc, "run", G_CALLBACK(on_incoming), NULL);
    if (tls_cert)
        g_print("Servidor NNTP de prueba en 127.0.0.1:%d (STARTTLS) y :%d (TLS)%s\n",
                port, tls_port, auth_user ? ", con contraseña" : "");
    else
        g_print("Servidor NNTP de prueba en 127.0.0.1:%d (sin cifrar)%s\n", port,
                auth_user ? ", con contraseña" : "");
    loop = g_main_loop_new(NULL, FALSE);
    g_main_loop_run(loop);
    return 0;
}
