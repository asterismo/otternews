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
#include "../src/feed.h"
#include "../src/feeds.h"
#include "../src/http.h"
#include "../src/store.h"
#include "../src/otternews.h"
#include "../src/migrate.h"
#include <glib/gstdio.h>
#include <gio/gio.h>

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
    g_assert_cmpstr(raw, ==, "Ana wrote:\n> hola\n>> viejo\n>\n> chau\n\n");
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

static void
test_html(void)
{
    char *t = mime_html_to_text(
        "<p>Hola <b>mundo</b>,&nbsp;con <a href=\"/nota\">un enlace</a> y "
        "<a href=\"https://x.org\">https://x.org</a>.</p>"
        "<blockquote><p>cita uno</p><p>cita dos</p></blockquote>"
        "<ul><li>uno</li><li>dos</li></ul><img src=\"f.png\" alt=\"Júpiter\">"
        "<pre>  a\n   b</pre><script>no()</script>&#191;fin&#x3F;",
        "https://blog.test/2026/");
    g_assert_cmpstr(t, ==,
        "Hola mundo, con un enlace[1] y https://x.org.\n\n"
        "> cita uno\n\n> cita dos\n\n"
        "• uno\n• dos\n\n[image: Júpiter][2]\n\n  a\n   b\n\n¿fin?\n\n"
        "Links:\n[1] https://blog.test/nota\n[2] https://blog.test/2026/f.png");
    g_free(t);
    t = mime_html_to_text("a<br>b<br><br><br>c &amp; <x", NULL);
    g_assert_cmpstr(t, ==, "a\nb\n\nc & <x");
    g_free(t);
}

static void
test_feeds(void)
{
    const char *rss =
        "<?xml version=\"1.0\" encoding=\"ISO-8859-1\"?>\n"
        "<rss version=\"2.0\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\" "
        "xmlns:content=\"http://purl.org/rss/1.0/modules/content/\"><channel>"
        "<title>Bit\xe1" "cora &amp; cielo</title><link>https://b.test/</link>"
        "<item><title>Saturno &nbsp;en oposici\xf3n</title><link>/saturno</link>"
        "<guid isPermaLink=\"false\">s1</guid><pubDate>Mon, 07 Dec 2026 23:44:00 GMT</pubDate>"
        "<dc:creator>Ana</dc:creator><description>corto</description>"
        "<content:encoded><![CDATA[<p>Texto <b>largo</b></p>]]></content:encoded></item>"
        "<item><description>Sin t\xedtulo, solo texto plano</description></item>"
        "</channel></rss>";
    const char *atom =
        "<feed xmlns=\"http://www.w3.org/2005/Atom\" xml:base=\"https://a.test/\">"
        "<title type=\"html\">&lt;b&gt;Atom&lt;/b&gt;</title>"
        "<link rel=\"self\" href=\"/feed.xml\"/><link href=\"https://a.test/\"/>"
        "<entry><title>Entrada</title><id>tag:a.test,2026:1</id>"
        "<link rel=\"alternate\" href=\"posts/1\"/>"
        "<updated>2026-12-07T23:44:00Z</updated><author><name>Beto</name></author>"
        "<content type=\"xhtml\"><div xmlns=\"http://www.w3.org/1999/xhtml\"><p>xhtml</p>"
        "</div></content></entry></feed>";
    const char *rdf =
        "<rdf:RDF xmlns:rdf=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\" "
        "xmlns=\"http://purl.org/rss/1.0/\" xmlns:dc=\"http://purl.org/dc/elements/1.1/\">"
        "<channel rdf:about=\"x\"><title>RDF</title><link>https://r.test/</link></channel>"
        "<item rdf:about=\"https://r.test/1\"><title>Uno</title><link>https://r.test/1</link>"
        "<dc:date>2026-12-07T20:44:00-03:00</dc:date></item></rdf:RDF>";
    const char *page =
        "<html><head><title>Blog</title><link rel=\"alternate\" "
        "type=\"application/atom+xml\" href=\"/atom.xml\"></head><body>hola</body></html>";
    Feed     *f;
    FeedItem *it;
    char     *u;
    GPtrArray *o;

    f = feed_parse(rss, strlen(rss), "https://b.test/rss", NULL);
    g_assert_nonnull(f);
    g_assert_cmpstr(f->title, ==, "Bitácora & cielo");
    g_assert_cmpuint(f->items->len, ==, 2);
    it = f->items->pdata[0];
    g_assert_cmpstr(it->title, ==, "Saturno en oposición");
    g_assert_cmpstr(it->link, ==, "https://b.test/saturno");
    g_assert_cmpstr(it->guid, ==, "s1");
    g_assert_cmpstr(it->author, ==, "Ana");
    g_assert_cmpint(it->date, ==, 1796687040);
    g_assert_true(it->html);
    g_assert_nonnull(strstr(it->content, "<b>largo</b>"));
    it = f->items->pdata[1];
    g_assert_cmpstr(it->title, ==, "Sin título, solo texto plano");
    g_assert_false(it->html);
    g_assert_nonnull(it->guid);
    feed_free(f);

    f = feed_parse(atom, strlen(atom), "https://a.test/feed.xml", NULL);
    g_assert_nonnull(f);
    g_assert_cmpstr(f->title, ==, "Atom");
    g_assert_cmpstr(f->link, ==, "https://a.test/");
    it = f->items->pdata[0];
    g_assert_cmpstr(it->link, ==, "https://a.test/posts/1");
    g_assert_cmpstr(it->author, ==, "Beto");
    g_assert_cmpint(it->date, ==, 1796687040);
    g_assert_true(it->html);
    g_assert_nonnull(strstr(it->content, "<p>xhtml</p>"));
    feed_free(f);

    f = feed_parse(rdf, strlen(rdf), NULL, NULL);
    g_assert_nonnull(f);
    g_assert_cmpuint(f->items->len, ==, 1);
    g_assert_cmpint(((FeedItem *) f->items->pdata[0])->date, ==, 1796687040);
    feed_free(f);

    g_assert_null(feed_parse(page, strlen(page), NULL, NULL));
    u = feed_discover(page, strlen(page), "https://a.test/blog/");
    g_assert_cmpstr(u, ==, "https://a.test/atom.xml");
    g_free(u);

    o = opml_parse("<opml><body><outline text=\"Carpeta\"><outline text=\"A &amp; B\" "
                   "xmlUrl=\"https://a.test/rss\" htmlUrl=\"https://a.test\"/></outline>"
                   "</body></opml>", 135, NULL);
    g_assert_nonnull(o);
    g_assert_cmpuint(o->len, ==, 1);
    g_assert_cmpstr(((OpmlEntry *) o->pdata[0])->title, ==, "A & B");
    u = opml_write(o, "Mis canales");
    g_ptr_array_free(o, TRUE);
    o = opml_parse(u, strlen(u), NULL);
    g_assert_cmpuint(o->len, ==, 1);
    g_assert_cmpstr(((OpmlEntry *) o->pdata[0])->url, ==, "https://a.test/rss");
    g_ptr_array_free(o, TRUE);
    g_free(u);
}

/* ---- un servidor HTTP de juguete, en un hilo, para los canales ---- */

static int  http_version = 1;        /* cambia el contenido de /feed.xml */
static int  http_hits;

static const char *
feed_body(void)
{
    return http_version == 1
        ? "<rss version=\"2.0\"><channel><title>Cielo</title><link>http://s.test/</link>"
          "<item><title>Dos</title><guid>g2</guid><link>http://s.test/2</link>"
          "<pubDate>Tue, 08 Dec 2026 01:00:00 GMT</pubDate><description>&lt;p&gt;dos "
          "&lt;a href=&quot;/x&quot;&gt;enlace&lt;/a&gt;&lt;/p&gt;</description></item>"
          "<item><title>Uno</title><guid>g1</guid>"
          "<pubDate>Mon, 07 Dec 2026 01:00:00 GMT</pubDate><description>uno</description>"
          "</item></channel></rss>"
        : "<rss version=\"2.0\"><channel><title>Cielo nuevo</title><link>http://s.test/</link>"
          "<item><title>Tres</title><guid>g3</guid>"
          "<pubDate>Wed, 09 Dec 2026 01:00:00 GMT</pubDate><description>tres</description></item>"
          "<item><title>Dos</title><guid>g2</guid>"
          "<pubDate>Tue, 08 Dec 2026 01:00:00 GMT</pubDate><description>dos</description></item>"
          "</channel></rss>";
}

static GBytes *
gzip_bytes(const char *s)
{
    GConverter   *z = G_CONVERTER(g_zlib_compressor_new(G_ZLIB_COMPRESSOR_FORMAT_GZIP, -1));
    GOutputStream *mem = g_memory_output_stream_new_resizable();
    GOutputStream *out = g_converter_output_stream_new(mem, z);
    GBytes       *b;
    g_output_stream_write_all(out, s, strlen(s), NULL, NULL, NULL);
    g_output_stream_close(out, NULL, NULL);
    b = g_memory_output_stream_steal_as_bytes(G_MEMORY_OUTPUT_STREAM(mem));
    g_object_unref(out);
    g_object_unref(mem);
    g_object_unref(z);
    return b;
}

static void
serve(GSocketConnection *c)
{
    GInputStream  *in = g_io_stream_get_input_stream(G_IO_STREAM(c));
    GOutputStream *out = g_io_stream_get_output_stream(G_IO_STREAM(c));
    GDataInputStream *d = g_data_input_stream_new(in);
    char    *line, *path = NULL, *inm = NULL;
    gboolean gz = FALSE;
    GString *r = g_string_new(NULL);

    g_filter_input_stream_set_close_base_stream(G_FILTER_INPUT_STREAM(d), FALSE);
    while ((line = g_data_input_stream_read_line(d, NULL, NULL, NULL))) {
        g_strchomp(line);
        if (!*line) {
            g_free(line);
            break;
        }
        if (!path && g_str_has_prefix(line, "GET ")) {
            char *sp = strchr(line + 4, ' ');
            path = g_strndup(line + 4, sp ? (gsize) (sp - line - 4) : strlen(line + 4));
        } else if (!g_ascii_strncasecmp(line, "If-None-Match:", 14)) {
            inm = g_strstrip(g_strdup(line + 14));
        } else if (!g_ascii_strncasecmp(line, "Accept-Encoding:", 16)) {
            gz = strstr(line, "gzip") != NULL;
        }
        g_free(line);
    }
    http_hits++;
    if (!g_strcmp0(path, "/feed.xml")) {
        char *etag = g_strdup_printf("\"v%d\"", http_version);
        if (!g_strcmp0(inm, etag)) {
            g_string_printf(r, "HTTP/1.1 304 Not Modified\r\nETag: %s\r\n"
                            "Connection: close\r\n\r\n", etag);
            g_output_stream_write_all(out, r->str, r->len, NULL, NULL, NULL);
        } else {
            GBytes *b = gz ? gzip_bytes(feed_body()) : g_bytes_new_static(feed_body(),
                                                                           strlen(feed_body()));
            g_string_printf(r, "HTTP/1.1 200 OK\r\nContent-Type: application/rss+xml\r\n"
                            "ETag: %s\r\n%sContent-Length: %" G_GSIZE_FORMAT "\r\n"
                            "Connection: close\r\n\r\n", etag,
                            gz ? "Content-Encoding: gzip\r\n" : "", g_bytes_get_size(b));
            g_output_stream_write_all(out, r->str, r->len, NULL, NULL, NULL);
            g_output_stream_write_all(out, g_bytes_get_data(b, NULL), g_bytes_get_size(b),
                                      NULL, NULL, NULL);
            g_bytes_unref(b);
        }
        g_free(etag);
    } else if (!g_strcmp0(path, "/moved")) {
        g_string_printf(r, "HTTP/1.1 301 Moved Permanently\r\nLocation: /feed.xml\r\n"
                        "Content-Length: 0\r\nConnection: close\r\n\r\n");
        g_output_stream_write_all(out, r->str, r->len, NULL, NULL, NULL);
    } else if (!g_strcmp0(path, "/blog/")) {
        const char *h = "<html><head><link rel=\"alternate\" type=\"application/atom+xml\" "
                        "href=\"../atom.xml\"></head><body>blog</body></html>";
        g_string_printf(r, "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: "
                        "%" G_GSIZE_FORMAT "\r\nConnection: close\r\n\r\n%s", strlen(h), h);
        g_output_stream_write_all(out, r->str, r->len, NULL, NULL, NULL);
    } else if (!g_strcmp0(path, "/atom.xml")) {
        /* en pedazos (chunked) */
        const char *p1 = "<feed xmlns=\"http://www.w3.org/2005/Atom\"><title>Blog</title>",
                   *p2 = "<entry><id>a1</id><title>Hola</title></entry></feed>";
        g_string_printf(r, "HTTP/1.1 200 OK\r\nContent-Type: application/atom+xml\r\n"
                        "Transfer-Encoding: chunked\r\nConnection: close\r\n\r\n"
                        "%zx\r\n%s\r\n%zx\r\n%s\r\n0\r\n\r\n", strlen(p1), p1, strlen(p2), p2);
        g_output_stream_write_all(out, r->str, r->len, NULL, NULL, NULL);
    } else {
        g_string_printf(r, "HTTP/1.1 404 Not Found\r\nContent-Length: 4\r\n"
                        "Connection: close\r\n\r\nnada");
        g_output_stream_write_all(out, r->str, r->len, NULL, NULL, NULL);
    }
    g_io_stream_close(G_IO_STREAM(c), NULL, NULL);
    g_object_unref(d);
    g_string_free(r, TRUE);
    g_free(path);
    g_free(inm);
}

static gpointer
http_thread(gpointer data)
{
    GSocketListener *l = data;
    GSocketConnection *c;
    while ((c = g_socket_listener_accept(l, NULL, NULL, NULL))) {
        serve(c);
        g_object_unref(c);
    }
    return NULL;
}

static void
test_feeds_http(void)
{
    char            *dir = g_dir_make_tmp("otternews-XXXXXX", NULL);
    GSocketListener *l = g_socket_listener_new();
    guint16          port = g_socket_listener_add_any_inet_port(l, NULL, NULL);
    char            *base, *u, *furl = NULL, *title = NULL, *site = NULL, *raw;
    guint            n = 0;
    GError          *err = NULL;
    FeedResult       r;
    GPtrArray       *ov;
    gint64           lo, hi;
    GBytes          *b;
    HttpResponse    *hr;

    g_assert_cmpuint(port, >, 0);
    g_setenv("XDG_DATA_HOME", dir, TRUE);
    g_thread_unref(g_thread_new("http", http_thread, l));
    base = g_strdup_printf("http://127.0.0.1:%u", port);

    /* 404 */
    u = g_strconcat(base, "/nada", NULL);
    hr = http_get(u, NULL, NULL, NULL, &err);
    g_assert_null(hr);
    g_assert_error(err, HTTP_ERROR, 404);
    g_clear_error(&err);
    g_free(u);

    /* una página que anuncia el canal; el canal viene en pedazos */
    u = g_strconcat(base, "/blog/", NULL);
    g_assert_true(feeds_probe(u, &furl, &title, &site, &n, &err));
    g_assert_no_error(err);
    g_assert_true(g_str_has_suffix(furl, "/atom.xml"));
    g_assert_cmpstr(title, ==, "Blog");
    g_assert_cmpuint(n, ==, 1);
    g_free(u); g_free(furl); g_free(title); g_free(site);

    /* redirección y gzip */
    u = g_strconcat(base, "/moved", NULL);
    g_assert_true(feeds_probe(u, &furl, &title, &site, &n, &err));
    g_assert_cmpstr(title, ==, "Cielo");
    g_assert_cmpuint(n, ==, 2);
    g_assert_true(g_str_has_suffix(furl, "/feed.xml"));
    g_free(u); g_free(title); g_free(site);

    /* primera vez: dos entradas, de la más vieja a la más nueva */
    g_assert_true(feeds_fetch("canal-1", furl, &r, &err));
    g_assert_no_error(err);
    g_assert_true(r.first_time);
    g_assert_cmpint(r.added, ==, 2);
    g_assert_cmpint(r.high, ==, 2);
    g_assert_cmpstr(r.title, ==, "Cielo");
    feed_result_clear(&r);
    ov = store_load_over(OTTER_FEEDS_ID, "canal-1");
    g_assert_cmpuint(ov->len, ==, 2);
    g_assert_cmpstr(((Overview *) ov->pdata[0])->subject, ==, "Uno");
    g_assert_cmpstr(((Overview *) ov->pdata[1])->subject, ==, "Dos");
    b = store_load_article(OTTER_FEEDS_ID, ((Overview *) ov->pdata[1])->msgid);
    g_assert_nonnull(b);
    {
        Article *a = article_parse(g_bytes_get_data(b, NULL), g_bytes_get_size(b));
        g_assert_cmpstr(article_header(a, "X-Link"), ==, "http://s.test/2");
        /* el HTML pasa a texto, con el enlace al pie */
        g_assert_nonnull(strstr(a->body, "dos enlace[1]"));
        g_assert_nonnull(strstr(a->body, "[1] http://s.test/x"));
        article_free(a);
    }
    g_bytes_unref(b);
    g_ptr_array_free(ov, TRUE);

    /* sin cambios: 304 */
    g_assert_true(feeds_fetch("canal-1", furl, &r, &err));
    g_assert_true(r.not_modified);
    g_assert_cmpint(r.high, ==, 2);
    feed_result_clear(&r);

    /* una entrada nueva; las conocidas no se repiten */
    http_version = 2;
    g_assert_true(feeds_fetch("canal-1", furl, &r, &err));
    g_assert_false(r.first_time);
    g_assert_cmpint(r.added, ==, 1);
    g_assert_cmpint(r.high, ==, 3);
    g_assert_cmpstr(r.title, ==, "Cielo nuevo");
    feed_result_clear(&r);
    g_assert_true(store_get_range(OTTER_FEEDS_ID, "canal-1", &lo, &hi));
    g_assert_cmpint(lo, ==, 1);
    g_assert_cmpint(hi, ==, 3);
    ov = store_load_over(OTTER_FEEDS_ID, "canal-1");
    g_assert_cmpuint(ov->len, ==, 3);
    g_assert_cmpstr(((Overview *) ov->pdata[2])->subject, ==, "Tres");
    g_ptr_array_free(ov, TRUE);

    /* quitar el canal borra su caché */
    raw = store_group_file(OTTER_FEEDS_ID, "canal-1", "");
    g_assert_true(g_file_test(raw, G_FILE_TEST_IS_DIR));
    feeds_add(furl, "Cielo", NULL);
    feeds_remove("canal-1");
    g_assert_false(g_file_test(raw, G_FILE_TEST_IS_DIR));
    g_free(raw);

    g_socket_listener_close(l);
    g_free(furl);
    g_free(base);
    g_free(dir);
}

static void
test_fold(void)
{
    char *f = otter_fold("¿Qué CÁMARA? Ñandú, Straße");
    g_assert_cmpstr(f, ==, "¿que camara? nandu, strasse");
    g_free(f);
}

/* Exportar todo cifrado con gpg y volver a abrirlo */
static void
test_migrate(void)
{
    char   *gh = g_dir_make_tmp("otgpgXXXXXX", NULL);
    char   *out = g_dir_make_tmp("otternews-XXXXXX", NULL);
    char   *cfg = otter_config_dir(), *data = otter_data_dir();
    char   *p, *file, *st, *txt = NULL, *gpg = g_find_program_in_path("gpg");
    GError *err = NULL;
    gsize   len;

    if (!gpg) {
        g_test_skip("no hay gpg");
        return;
    }
    g_free(gpg);
    g_setenv("GNUPGHOME", gh, TRUE);       /* no tocar el ~/.gnupg de nadie */
    g_chmod(gh, 0700);
    g_mkdir_with_parents(cfg, 0700);
    p = g_build_filename(cfg, "passwords", NULL);
    g_assert_true(g_file_set_contents(p, "[servidor-1]\npassword=secreto-muy-secreto\n", -1, NULL));
    g_free(p);
    p = g_build_filename(data, "servidor-1", "articulos", NULL);
    g_mkdir_with_parents(p, 0700);
    g_free(p);
    p = g_build_filename(data, "servidor-1", "articulos", "x.txt", NULL);
    g_assert_true(g_file_set_contents(p, "Subject: hola\n\ncuerpo\n", -1, NULL));
    g_free(p);

    file = g_build_filename(out, "todo.tar.gz.gpg", NULL);
    g_assert_true(migrate_export_to(file, "clave de prueba", TRUE, &err));
    g_assert_no_error(err);
    /* cifrado: la contraseña guardada no se ve */
    g_assert_true(g_file_get_contents(file, &txt, &len, NULL));
    g_assert_null(g_strstr_len(txt, len, "secreto-muy-secreto"));
    g_free(txt);

    /* contraseña equivocada */
    st = g_build_filename(out, "a", NULL);
    g_mkdir(st, 0700);
    g_assert_false(migrate_unpack(file, "otra", st, &err));
    g_assert_error(err, g_quark_from_static_string("otternews-migrar"), 2);
    g_clear_error(&err);
    g_free(st);

    /* la buena */
    st = g_build_filename(out, "b", NULL);
    g_mkdir(st, 0700);
    g_assert_true(migrate_unpack(file, "clave de prueba", st, &err));
    g_assert_no_error(err);
    p = g_build_filename(st, "config", "passwords", NULL);
    g_assert_true(g_file_get_contents(p, &txt, NULL, NULL));
    g_assert_nonnull(strstr(txt, "secreto-muy-secreto"));
    g_free(txt);
    g_free(p);
    p = g_build_filename(st, "cache", "servidor-1", "articulos", "x.txt", NULL);
    g_assert_true(g_file_test(p, G_FILE_TEST_EXISTS));
    g_free(p);
    g_free(st);

    /* sin la caché */
    g_assert_true(migrate_export_to(file, "clave de prueba", FALSE, &err));
    st = g_build_filename(out, "c", NULL);
    g_mkdir(st, 0700);
    g_assert_true(migrate_unpack(file, "clave de prueba", st, &err));
    p = g_build_filename(st, "cache", NULL);
    g_assert_false(g_file_test(p, G_FILE_TEST_EXISTS));
    g_free(p);
    g_free(st);

    /* algo que no es nuestro */
    p = g_build_filename(out, "otro.gpg", NULL);
    g_file_set_contents(p, "no soy un archivo cifrado", -1, NULL);
    st = g_build_filename(out, "d", NULL);
    g_mkdir(st, 0700);
    g_assert_false(migrate_unpack(p, "clave de prueba", st, &err));
    g_assert_nonnull(err);
    g_clear_error(&err);
    g_free(st);
    g_free(p);

    {
        char *argv[] = { "rm", "-rf", out, gh, NULL };
        char *kill[] = { "gpgconf", "--kill", "gpg-agent", NULL };
        g_spawn_sync(NULL, kill, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL |
                     G_SPAWN_STDOUT_TO_DEV_NULL, NULL, NULL, NULL, NULL, NULL, NULL);
        g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL, NULL, NULL);
    }
    g_free(file);
    g_free(out);
    g_free(gh);
    g_free(cfg);
    g_free(data);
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
    g_test_add_func("/mime/html", test_html);
    g_test_add_func("/canales/rss-atom-rdf-opml", test_feeds);
    g_test_add_func("/canales/http", test_feeds_http);
    g_test_add_func("/buscar/sin-tildes", test_fold);
    g_test_add_func("/migrar/exportar-importar-todo", test_migrate);
    return g_test_run();
}
