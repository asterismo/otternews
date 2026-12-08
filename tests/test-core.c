/* test-core.c - pruebas del núcleo: MIME, fechas, hilos, .newsrc
 *
 *   make check
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <glib.h>
#include <glib/gstdio.h>
#include "../src/mime.h"
#include "../src/threader.h"
#include "../src/newsrc.h"
#include "../src/server.h"
#include "../src/prefs.h"
#include "../src/backup.h"

static void
test_words(void)
{
    char *s;

    s = mime_decode_words("=?UTF-8?B?wqFIb2xhIG11bmRvIQ==?=");
    g_assert_cmpstr(s, ==, "¡Hola mundo!");
    g_free(s);
    /* dos palabras seguidas: se quita el espacio del medio */
    s = mime_decode_words("=?ISO-8859-1?Q?Jos=E9?= =?ISO-8859-1?Q?_P=E9rez?=");
    g_assert_cmpstr(s, ==, "José Pérez");
    g_free(s);
    /* un carácter partido entre dos palabras */
    s = mime_decode_words("=?UTF-8?B?w6E=?= =?UTF-8?B?w7E=?= y listo");
    g_assert_cmpstr(s, ==, "áñ y listo");
    g_free(s);
    s = mime_decode_words("Re: =?utf-8?q?caf=C3=A9?= con leche");
    g_assert_cmpstr(s, ==, "Re: café con leche");
    g_free(s);
    /* 8 bits sueltos en Windows-1252 */
    s = mime_decode_words("Ca\xf1" "a");
    g_assert_cmpstr(s, ==, "Caña");
    g_free(s);
    s = mime_decode_words("=?bogus?Q?x?= normal");
    g_assert_true(g_utf8_validate(s, -1, NULL));
    g_free(s);

    s = mime_encode_words("ascii puro");
    g_assert_cmpstr(s, ==, "ascii puro");
    g_free(s);
    s = mime_encode_words("Ñandú 🦦");
    g_assert_true(g_str_has_prefix(s, "=?UTF-8?B?"));
    {
        char *back = mime_decode_words(s);
        g_assert_cmpstr(back, ==, "Ñandú 🦦");
        g_free(back);
    }
    g_free(s);
}

static void
test_dates(void)
{
    g_assert_cmpint(mime_parse_date("Mon, 07 Dec 2026 20:44:00 -0300"), ==, 1796687040);
    g_assert_cmpint(mime_parse_date("7 Dec 2026 23:44:00 GMT"), ==, 1796687040);
    g_assert_cmpint(mime_parse_date("Mon, 7 Dec 2026 23:44:00 +0000 (UTC)"), ==, 1796687040);
    g_assert_cmpint(mime_parse_date("07 Dec 26 23:44 UT"), ==, 1796687040);
    g_assert_cmpint(mime_parse_date("basura"), ==, 0);
    {
        char  *f = mime_format_date(1796687040);
        gint64 back = mime_parse_date(f);
        g_assert_cmpint(back, ==, 1796687040);
        g_free(f);
    }
}

static void
test_names(void)
{
    char *s;
    s = mime_display_name("Ana Pérez <ana@tilde.club>");
    g_assert_cmpstr(s, ==, "Ana Pérez");
    g_free(s);
    s = mime_display_name("\"Pérez, Ana\" <ana@tilde.club>");
    g_assert_cmpstr(s, ==, "Pérez, Ana");
    g_free(s);
    s = mime_display_name("ana@tilde.club (Ana)");
    g_assert_cmpstr(s, ==, "Ana");
    g_free(s);
    s = mime_display_name("ana@tilde.club");
    g_assert_cmpstr(s, ==, "ana");
    g_free(s);
    s = mime_display_name("<ana@tilde.club>");
    g_assert_cmpstr(s, ==, "ana");
    g_free(s);
    s = mime_address("Ana <ana@tilde.club>");
    g_assert_cmpstr(s, ==, "ana@tilde.club");
    g_free(s);

    s = mime_strip_re("Re: RE: Fwd: AW: hola");
    g_assert_cmpstr(s, ==, "hola");
    g_free(s);
    s = mime_strip_re("Re[2]: hola");
    g_assert_cmpstr(s, ==, "hola");
    g_free(s);
    g_assert_true(mime_is_reply("re: x"));
    g_assert_false(mime_is_reply("Reunión: x"));
}

static void
test_refs(void)
{
    char **r = mime_parse_refs("<a@x> <b@y>\n\t<c@z> basura <>");
    g_assert_cmpuint(g_strv_length(r), ==, 3);
    g_assert_cmpstr(r[2], ==, "<c@z>");
    g_strfreev(r);
}

static void
test_overview(void)
{
    const char *l = "42\t=?UTF-8?Q?Ma=C3=B1ana?=\tAna <ana@x>\t"
                    "Mon, 07 Dec 2026 20:44:00 -0300\t<m42@x>\t<m1@x> <m2@x>\t1234\t20\tXref: x";
    Overview *o = overview_parse(l, strlen(l));
    g_assert_nonnull(o);
    g_assert_cmpint(o->number, ==, 42);
    g_assert_cmpstr(o->subject, ==, "Mañana");
    g_assert_cmpstr(o->author, ==, "Ana");
    g_assert_cmpstr(o->msgid, ==, "<m42@x>");
    g_assert_cmpuint(g_strv_length(o->refs), ==, 2);
    g_assert_cmpint(o->lines, ==, 20);
    overview_free(o);
    g_assert_null(overview_parse("basura", 6));
}

static Article *
parse(const char *raw)
{
    return article_parse(raw, strlen(raw));
}

static void
test_articles(void)
{
    Article *a;
    char    *s;

    a = parse("From: Ana <ana@x>\nSubject: =?UTF-8?B?wqFIb2xhIQ==?=\n"
              "Content-Type: text/plain; charset=ISO-8859-1\n"
              "Content-Transfer-Encoding: quoted-printable\n\n"
              "Ca=F1a de az=FAcar, l=EDnea muy larga que se par=\nte en dos.\n");
    s = article_header_decoded(a, "subject");
    g_assert_cmpstr(s, ==, "¡Hola!");
    g_free(s);
    g_assert_cmpstr(a->body, ==, "Caña de azúcar, línea muy larga que se parte en dos.");
    article_free(a);

    a = parse("Subject: b64\nContent-Type: text/plain; charset=utf-8\n"
              "Content-Transfer-Encoding: base64\n\n8J+mpiBudXRyaWE=\n");
    g_assert_cmpstr(a->body, ==, "🦦 nutria");
    article_free(a);

    /* format=flowed con citas */
    a = parse("Content-Type: text/plain; charset=utf-8; format=flowed\n\n"
              "> Esto es una \n> cita.\nY esta es \nla respuesta.\n-- \nfirma\n");
    g_assert_cmpstr(a->body, ==, "> Esto es una cita.\nY esta es la respuesta.\n-- \nfirma");
    article_free(a);

    /* multipart: se muestra el texto y se avisan los adjuntos */
    a = parse("MIME-Version: 1.0\n"
              "Content-Type: multipart/mixed; boundary=\"XYZ\"\n\n"
              "preámbulo\n--XYZ\nContent-Type: multipart/alternative; boundary=ALT\n\n"
              "--ALT\nContent-Type: text/plain; charset=utf-8\n\nTexto plano\n"
              "--ALT\nContent-Type: text/html\n\n<p>HTML</p>\n--ALT--\n"
              "--XYZ\nContent-Type: image/png; name=\"foto.png\"\n"
              "Content-Transfer-Encoding: base64\n\niVBORw0KGgo=\n--XYZ--\n");
    g_assert_true(g_str_has_prefix(a->body, "Texto plano"));
    g_assert_nonnull(strstr(a->body, "foto.png"));
    g_assert_null(strstr(a->body, "HTML"));
    article_free(a);

    /* solo HTML: a texto */
    a = parse("Content-Type: text/html; charset=utf-8\n\n"
              "<html><style>p{}</style><p>Hola &amp; chau</p><p>otra&nbsp;l&iacute;nea</p>");
    g_assert_true(g_str_has_prefix(a->body, "Hola & chau"));
    article_free(a);

    /* sin Content-Type y con Latin-1 crudo */
    a = parse("Subject: x\n\nperd\xf3n\n");
    g_assert_cmpstr(a->body, ==, "perdón");
    article_free(a);

    /* encabezados plegados */
    a = parse("References: <a@x>\n <b@x>\nSubject: uno\n\tdos\n\ncuerpo");
    g_assert_cmpstr(article_header(a, "subject"), ==, "uno\tdos");
    g_assert_nonnull(strstr(article_header(a, "references"), "<b@x>"));
    article_free(a);
}

static void
test_post(void)
{
    Identity id = { "Ana Pérez", "ana@tilde.club", "Tilde Club", "ana\n~tilde" };
    char    *refs[] = { "<a@x>", "<b@x>", NULL };
    char    *raw = mime_build_post(&id, "tilde.test, tilde.misc", "tilde.misc",
                                   "Re: ñandú", "Hola\r\n.punto\n", refs);
    Article *a = parse(raw);
    char    *s;

    g_assert_nonnull(strstr(raw, "Newsgroups: tilde.test,tilde.misc\n"));
    g_assert_nonnull(strstr(raw, "Followup-To: tilde.misc\n"));
    g_assert_nonnull(strstr(raw, "References: <a@x>\n <b@x>\n"));
    g_assert_nonnull(strstr(raw, "Content-Type: text/plain; charset=UTF-8\n"));
    s = article_header_decoded(a, "From");
    g_assert_cmpstr(s, ==, "Ana Pérez <ana@tilde.club>");
    g_free(s);
    s = article_header_decoded(a, "Subject");
    g_assert_cmpstr(s, ==, "Re: ñandú");
    g_free(s);
    g_assert_cmpstr(a->body, ==, "Hola\n.punto\n\n-- \nana\n~tilde");
    g_assert_cmpint(mime_parse_date(article_header(a, "Date")), >, 0);
    article_free(a);
    g_free(raw);

    raw = mime_quote_reply("Ana", "\nhola\n> viejo\n\nchau\n-- \nfirma\n");
    g_assert_cmpstr(raw, ==, "Ana escribió:\n> hola\n>> viejo\n>\n> chau\n\n");
    g_free(raw);

    raw = mime_wrap_text("uno dos tres cuatro cinco\n> cita larga que no se toca nunca", 10);
    g_assert_cmpstr(raw, ==, "uno dos\ntres\ncuatro\ncinco\n> cita larga que no se toca nunca");
    g_free(raw);
}

static Overview *
ov(gint64 n, const char *subj, const char *id, const char *refs, gint64 date)
{
    Overview *o = g_new0(Overview, 1);
    o->number = n;
    o->subject = g_strdup(subj);
    o->from = g_strdup("x <x@x>");
    o->author = g_strdup("x");
    o->msgid = g_strdup(id);
    o->refs = mime_parse_refs(refs);
    o->date = date;
    return o;
}

static void
test_threads(void)
{
    GPtrArray *v = g_ptr_array_new_with_free_func((GDestroyNotify) overview_free);
    GPtrArray *topics, *chrono;
    Topic     *t;

    g_ptr_array_add(v, ov(1, "Hola", "<1@x>", NULL, 100));
    g_ptr_array_add(v, ov(2, "Re: Hola", "<2@x>", "<1@x>", 200));
    g_ptr_array_add(v, ov(3, "Re: Hola", "<3@x>", "<1@x> <2@x>", 300));
    g_ptr_array_add(v, ov(4, "Re: Hola", "<4@x>", "<1@x>", 250));
    /* respuesta a un artículo que ya expiró: cuelga del mismo tema */
    g_ptr_array_add(v, ov(5, "Re: Hola", "<5@x>", "<viejo@x> <1@x>", 260));
    /* referencias perdidas: se une por asunto */
    g_ptr_array_add(v, ov(6, "Re: Hola", "<6@x>", NULL, 400));
    /* otro tema, más viejo */
    g_ptr_array_add(v, ov(7, "Otro", "<7@x>", NULL, 50));
    /* respuesta cuyo padre nunca vimos y sin raíz conocida */
    g_ptr_array_add(v, ov(8, "Re: Perdido", "<8@x>", "<nunca@x>", 500));
    /* bucle en las referencias: no se cuelga */
    g_ptr_array_add(v, ov(9, "Bucle", "<9@x>", "<10@x>", 600));
    g_ptr_array_add(v, ov(10, "Re: Bucle", "<10@x>", "<9@x>", 610));

    topics = threader_build(v);
    g_assert_cmpuint(topics->len, ==, 4);
    t = topics->pdata[0];
    g_assert_cmpstr(t->subject, ==, "Bucle");
    g_assert_cmpuint(t->tree->len, ==, 2);
    t = topics->pdata[1];
    g_assert_cmpstr(t->subject, ==, "Perdido");
    t = topics->pdata[2];
    g_assert_cmpstr(t->subject, ==, "Hola");
    g_assert_cmpuint(t->tree->len, ==, 6);
    g_assert_cmpint(t->last, ==, 400);
    g_assert_cmpint(((TPost *) t->tree->pdata[0])->depth, ==, 0);
    g_assert_cmpint(((TPost *) t->tree->pdata[1])->ov->number, ==, 2);
    g_assert_cmpint(((TPost *) t->tree->pdata[2])->ov->number, ==, 3);
    g_assert_cmpint(((TPost *) t->tree->pdata[2])->depth, ==, 2);
    chrono = topic_chronological(t);
    g_assert_cmpint(((TPost *) chrono->pdata[1])->ov->number, ==, 2);
    g_assert_cmpint(((TPost *) chrono->pdata[2])->ov->number, ==, 4);
    g_assert_cmpint(((TPost *) chrono->pdata[5])->ov->number, ==, 6);
    g_ptr_array_free(chrono, TRUE);
    t = topics->pdata[3];
    g_assert_cmpstr(t->subject, ==, "Otro");
    g_ptr_array_free(topics, TRUE);
    g_ptr_array_free(v, TRUE);
}

static void
test_newsrc(void)
{
    char   *dir = g_dir_make_tmp("otternews-XXXXXX", NULL), *data = NULL, *path;
    Newsrc *nr;

    g_setenv("XDG_CONFIG_HOME", dir, TRUE);
    nr = newsrc_get("prueba");
    newsrc_set_subscribed(nr, "tilde.b", TRUE);
    newsrc_set_subscribed(nr, "tilde.a", TRUE);
    newsrc_mark_range(nr, "tilde.a", 1, 10, TRUE);
    newsrc_mark(nr, "tilde.a", 12, TRUE);
    newsrc_mark(nr, "tilde.a", 11, TRUE);
    newsrc_mark(nr, "tilde.a", 5, FALSE);
    g_assert_true(newsrc_is_read(nr, "tilde.a", 11));
    g_assert_false(newsrc_is_read(nr, "tilde.a", 5));
    g_assert_cmpint(newsrc_count_unread(nr, "tilde.a", 1, 20), ==, 9);
    g_assert_cmpuint(newsrc_subscribed(nr)->len, ==, 2);
    g_assert_cmpstr(newsrc_subscribed(nr)->pdata[0], ==, "tilde.b");
    newsrc_set_subscribed(nr, "tilde.b", FALSE);
    newsrc_save_all();

    path = g_build_filename(dir, "otternews", "newsrc-prueba", NULL);
    g_assert_true(g_file_get_contents(path, &data, NULL, NULL));
    g_assert_cmpstr(data, ==, "tilde.a: 1-4,6-12\n");
    g_free(data);
    g_free(path);
    g_free(dir);
}

static void
test_backup(void)
{
    char      *dir = g_dir_make_tmp("otternews-XXXXXX", NULL);
    char      *path = g_build_filename(dir, "respaldo.conf", NULL), *text;
    Server    *s;
    BackupInfo info;
    guint      added, updated;
    GStatBuf   st;

    g_setenv("XDG_CONFIG_HOME", dir, TRUE);
    prefs_load();
    /* dos servidores, uno con contraseña */
    s = server_new();
    s->host = g_strdup("news.tilde.club");
    s->name = g_strdup("tilde.club");
    s->email = g_strdup("ana@tilde.club");
    s->signature = g_strdup("ana\n~tilde");
    servers_add(s);
    s = server_new();
    s->host = g_strdup("news.tilde.green");
    s->user = g_strdup("ana");
    s->password = g_strdup("secreto");
    servers_add(s);
    newsrc_set_subscribed(newsrc_get("servidor-1"), "tilde.club", TRUE);
    newsrc_mark_range(newsrc_get("servidor-1"), "tilde.club", 1, 50, TRUE);
    prefs.view = VIEW_TREE;
    g_assert_true(backup_export(path, FALSE, NULL));
    g_assert_cmpint(g_stat(path, &st), ==, 0);
    g_assert_cmpint(st.st_mode & 0777, ==, 0600);
    g_assert_true(backup_peek(path, &info, NULL));
    g_assert_cmpuint(info.servers, ==, 2);
    g_assert_false(info.passwords);
    backup_info_clear(&info);

    /* otra instalación: ya tiene tilde.club con otras marcas */
    g_ptr_array_set_size(servers_get(), 0);
    newsrc_forget("servidor-1");
    newsrc_forget("servidor-2");
    s = server_new();
    s->host = g_strdup("NEWS.tilde.club");
    s->name = g_strdup("viejo");
    servers_add(s);
    newsrc_mark_range(newsrc_get("servidor-1"), "tilde.club", 40, 60, TRUE);
    prefs.view = VIEW_CONVERSATION;

    g_assert_true(backup_import(path, TRUE, &added, &updated, NULL));
    g_assert_cmpuint(added, ==, 1);
    g_assert_cmpuint(updated, ==, 1);
    g_assert_cmpuint(servers_get()->len, ==, 2);
    s = servers_find("servidor-1");
    g_assert_cmpstr(s->name, ==, "tilde.club");
    g_assert_cmpstr(s->signature, ==, "ana\n~tilde");
    s = servers_find("servidor-2");
    g_assert_cmpstr(s->host, ==, "news.tilde.green");
    g_assert_null(s->password);       /* el respaldo no tenía contraseñas */
    g_assert_cmpint(prefs.view, ==, VIEW_TREE);
    text = newsrc_to_text(newsrc_get("servidor-1"));
    g_assert_cmpstr(text, ==, "tilde.club: 1-60\n");
    g_free(text);

    /* con contraseñas */
    g_assert_true(backup_export(path, TRUE, NULL));
    g_assert_true(backup_peek(path, &info, NULL));
    g_assert_true(info.passwords);
    backup_info_clear(&info);
    {
        GError *err = NULL;
        char   *bad = g_build_filename(dir, "otro.conf", NULL);
        g_file_set_contents(bad, "[grupo]\nclave=1\n", -1, NULL);
        g_assert_false(backup_peek(bad, &info, &err));
        g_assert_nonnull(err);
        g_error_free(err);
        g_free(bad);
    }
    g_free(path);
    g_free(dir);
}

int
main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/mime/palabras", test_words);
    g_test_add_func("/mime/fechas", test_dates);
    g_test_add_func("/mime/nombres", test_names);
    g_test_add_func("/mime/referencias", test_refs);
    g_test_add_func("/mime/overview", test_overview);
    g_test_add_func("/mime/articulos", test_articles);
    g_test_add_func("/mime/publicar", test_post);
    g_test_add_func("/hilos/jwz", test_threads);
    g_test_add_func("/newsrc/marcas", test_newsrc);
    g_test_add_func("/respaldo/exportar-importar", test_backup);
    return g_test_run();
}
