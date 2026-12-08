/* feed.c - canales RSS 2.0, RSS 1.0 (RDF) y Atom, con libxml2
 *
 * libxml2 en modo «recuperar»: muchos canales reales traen entidades de
 * HTML (&nbsp;) o XML mal formado, y se leen igual. Nunca se resuelven
 * entidades externas ni se baja nada de la red al leer (XML_PARSE_NONET).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include <libxml/parser.h>
#include <libxml/tree.h>
#include <libxml/HTMLparser.h>
#include "feed.h"
#include "mime.h"
#include "i18n.h"

#define NS_ATOM    "http://www.w3.org/2005/Atom"
#define NS_CONTENT "http://purl.org/rss/1.0/modules/content/"
#define NS_DC      "http://purl.org/dc/elements/1.1/"

#define FEED_ERROR (g_quark_from_static_string("otternews-canal"))

static const int XML_OPTS = XML_PARSE_RECOVER | XML_PARSE_NONET | XML_PARSE_NOERROR |
                            XML_PARSE_NOWARNING | XML_PARSE_NOCDATA;

static void
item_free(FeedItem *i)
{
    g_free(i->guid);
    g_free(i->title);
    g_free(i->link);
    g_free(i->author);
    g_free(i->content);
    g_free(i);
}

void
feed_free(Feed *f)
{
    if (!f)
        return;
    g_free(f->title);
    g_free(f->link);
    g_ptr_array_free(f->items, TRUE);
    g_free(f);
}

/* ---------- utilidades sobre el árbol ---------- */

static gboolean
is(xmlNodePtr n, const char *name, const char *ns)
{
    if (!n || n->type != XML_ELEMENT_NODE || strcmp((const char *) n->name, name) != 0)
        return FALSE;
    if (!ns)
        return TRUE;
    return n->ns && n->ns->href && !strcmp((const char *) n->ns->href, ns);
}

/* Primer hijo con ese nombre; ns NULL = cualquier espacio de nombres */
static xmlNodePtr
child(xmlNodePtr n, const char *name, const char *ns)
{
    xmlNodePtr c;
    for (c = n ? n->children : NULL; c; c = c->next)
        if (is(c, name, ns))
            return c;
    return NULL;
}

/* Hijo sin espacio de nombres o con el de RSS: evita confundir dc:title */
static xmlNodePtr
plain_child(xmlNodePtr n, const char *name)
{
    xmlNodePtr c;
    for (c = n ? n->children : NULL; c; c = c->next)
        if (is(c, name, NULL) &&
            (!c->ns || !c->ns->href ||
             (strcmp((const char *) c->ns->href, NS_DC) != 0 &&
              strcmp((const char *) c->ns->href, NS_CONTENT) != 0)))
            return c;
    return NULL;
}

static char *
text_of(xmlNodePtr n)
{
    xmlChar *t;
    char    *r;
    if (!n)
        return NULL;
    t = xmlNodeGetContent(n);
    if (!t)
        return NULL;
    r = g_strstrip(g_strdup((const char *) t));
    xmlFree(t);
    if (!*r) {
        g_free(r);
        return NULL;
    }
    return r;
}

static char *
attr(xmlNodePtr n, const char *name)
{
    xmlChar *v = xmlGetProp(n, (const xmlChar *) name);
    char    *r;
    if (!v)
        return NULL;
    r = g_strstrip(g_strdup((const char *) v));
    xmlFree(v);
    return r;
}

/* Un título en una línea, sin etiquetas HTML (Atom type="html", o RSS
 * que mete <b> en el título) */
static char *
clean_title(char *t)
{
    GString *out;
    char    *p, *dec;
    gboolean sp = FALSE;

    if (!t)
        return NULL;
    if (strchr(t, '<') || strchr(t, '&')) {
        dec = mime_html_to_text(t, NULL);
        g_free(t);
        t = dec;
    }
    out = g_string_new(NULL);
    for (p = t; *p; p++) {
        if (g_ascii_isspace(*p)) {
            sp = out->len > 0;
            continue;
        }
        if (sp)
            g_string_append_c(out, ' ');
        sp = FALSE;
        g_string_append_c(out, *p);
    }
    g_free(t);
    return g_string_free(out, FALSE);
}

static char *
absolute(const char *base, char *link)
{
    char *r;
    if (!link || !base || strstr(link, "://"))
        return link;
    r = g_uri_resolve_relative(base, link, G_URI_FLAGS_NONE, NULL);
    if (!r)
        return link;
    g_free(link);
    return r;
}

static gint64
parse_any_date(const char *s)
{
    gint64     t;
    GDateTime *dt;
    GTimeZone *utc;

    if (!s || !*s)
        return 0;
    t = mime_parse_date(s);
    if (t)
        return t;
    utc = g_time_zone_new_utc();
    dt = g_date_time_new_from_iso8601(s, utc);    /* Atom, dc:date */
    g_time_zone_unref(utc);
    if (!dt)
        return 0;
    t = g_date_time_to_unix(dt);
    g_date_time_unref(dt);
    return t;
}

static gboolean
looks_html(const char *s)
{
    const char *p;
    for (p = s; p && (p = strchr(p, '<')); p++)
        if (g_ascii_isalpha(p[1]) || p[1] == '/' || p[1] == '!')
            return TRUE;
    return s && strchr(s, '&') && strchr(s, ';');
}

static void
finish_item(FeedItem *it, const char *base)
{
    it->link = absolute(base, it->link);
    if (!it->guid)
        it->guid = g_strdup(it->link);
    if (!it->guid) {
        char *k = g_strdup_printf("%s|%s", it->title ? it->title : "",
                                  it->content ? it->content : "");
        it->guid = g_compute_checksum_for_string(G_CHECKSUM_SHA1, k, -1);
        g_free(k);
    }
    if (!it->title) {
        /* sin título: el principio del texto */
        char *t = it->content ? (it->html ? mime_html_to_text(it->content, NULL)
                                          : g_strdup(it->content)) : g_strdup("");
        char *nl;
        g_strstrip(t);
        nl = strchr(t, '\n');
        if (nl)
            *nl = '\0';
        if (g_utf8_strlen(t, -1) > 80) {
            char *cut = g_utf8_offset_to_pointer(t, 77);
            strcpy(cut, "…");
        }
        it->title = *t ? t : (g_free(t), g_strdup(_("(untitled)")));
    }
}

/* ---------- RSS 2.0 y RSS 1.0 ---------- */

static FeedItem *
rss_item(xmlNodePtr n, const char *base)
{
    FeedItem  *it = g_new0(FeedItem, 1);
    xmlNodePtr c;

    it->title = clean_title(text_of(plain_child(n, "title")));
    if (!it->title)
        it->title = clean_title(text_of(child(n, "title", NS_DC)));
    it->link = text_of(plain_child(n, "link"));
    c = plain_child(n, "guid");
    it->guid = text_of(c);
    if (!it->link && c) {
        char *perm = attr(c, "isPermaLink");
        if ((!perm || g_ascii_strcasecmp(perm, "false") != 0) && it->guid &&
            strstr(it->guid, "://"))
            it->link = g_strdup(it->guid);
        g_free(perm);
    }
    if (!it->guid) {          /* RSS 1.0: rdf:about */
        xmlChar *about = xmlGetProp(n, (const xmlChar *) "about");
        if (about) {
            it->guid = g_strdup((const char *) about);
            xmlFree(about);
        }
    }
    {
        char *d = text_of(plain_child(n, "pubDate"));
        if (!d)
            d = text_of(child(n, "date", NS_DC));
        it->date = parse_any_date(d);
        g_free(d);
    }
    it->author = text_of(child(n, "creator", NS_DC));
    if (!it->author) {
        char *a = text_of(plain_child(n, "author"));
        if (a) {     /* "ana@x (Ana)" */
            it->author = mime_display_name(a);
            g_free(a);
        }
    }
    it->content = text_of(child(n, "encoded", NS_CONTENT));
    if (!it->content)
        it->content = text_of(plain_child(n, "description"));
    it->html = it->content && looks_html(it->content);
    finish_item(it, base);
    return it;
}

/* ---------- Atom ---------- */

static char *
atom_text(xmlNodePtr n, gboolean *html)
{
    char *type;
    if (!n)
        return NULL;
    type = attr(n, "type");
    if (type && !strcmp(type, "xhtml")) {
        /* el contenido es XHTML de verdad: se copia como HTML */
        xmlBufferPtr b = xmlBufferCreate();
        xmlNodePtr   c;
        char        *r;
        for (c = n->children; c; c = c->next)
            xmlNodeDump(b, n->doc, c, 0, 0);
        r = g_strdup((const char *) xmlBufferContent(b));
        xmlBufferFree(b);
        g_free(type);
        if (html)
            *html = TRUE;
        return r;
    }
    if (html)
        *html = type && (!strcmp(type, "html") || strstr(type, "html"));
    g_free(type);
    return text_of(n);
}

static FeedItem *
atom_entry(xmlNodePtr n, const char *base)
{
    FeedItem  *it = g_new0(FeedItem, 1);
    xmlNodePtr c;
    gboolean   html = FALSE;
    char      *t;

    t = atom_text(child(n, "title", NS_ATOM), NULL);
    it->title = clean_title(t);
    it->guid = text_of(child(n, "id", NS_ATOM));
    for (c = n->children; c; c = c->next) {
        char *rel;
        if (!is(c, "link", NS_ATOM))
            continue;
        rel = attr(c, "rel");
        if (!rel || !strcmp(rel, "alternate")) {
            g_free(it->link);
            it->link = attr(c, "href");
            g_free(rel);
            if (it->link)
                break;
        }
        g_free(rel);
    }
    {
        char *d = text_of(child(n, "published", NS_ATOM));
        if (!d)
            d = text_of(child(n, "updated", NS_ATOM));
        it->date = parse_any_date(d);
        g_free(d);
    }
    c = child(n, "author", NS_ATOM);
    if (c)
        it->author = text_of(child(c, "name", NS_ATOM));
    it->content = atom_text(child(n, "content", NS_ATOM), &html);
    if (!it->content)
        it->content = atom_text(child(n, "summary", NS_ATOM), &html);
    it->html = html || (it->content && looks_html(it->content));
    {
        xmlChar *b = xmlNodeGetBase(n->doc, n);   /* xml:base */
        finish_item(it, b ? (const char *) b : base);
        if (b)
            xmlFree(b);
    }
    return it;
}

/* ---------- entrada ---------- */

Feed *
feed_parse(const char *data, gsize len, const char *base_url, GError **err)
{
    xmlDocPtr  doc;
    xmlNodePtr root, chan, n;
    Feed      *f;

    if (!data || !len)
        return NULL;
    doc = xmlReadMemory(data, (int) MIN(len, (gsize) G_MAXINT), base_url, NULL, XML_OPTS);
    if (!doc)
        return NULL;
    root = xmlDocGetRootElement(doc);
    if (!root || (!is(root, "rss", NULL) && !is(root, "RDF", NULL) &&
                  !is(root, "feed", NS_ATOM) && !is(root, "feed", NULL))) {
        xmlFreeDoc(doc);
        return NULL;
    }
    f = g_new0(Feed, 1);
    f->items = g_ptr_array_new_with_free_func((GDestroyNotify) item_free);

    if (is(root, "feed", NULL)) {
        f->title = clean_title(atom_text(child(root, "title", NS_ATOM), NULL));
        for (n = root->children; n; n = n->next) {
            char *rel;
            if (!is(n, "link", NS_ATOM))
                continue;
            rel = attr(n, "rel");
            if (!rel || !strcmp(rel, "alternate")) {
                g_free(f->link);
                f->link = absolute(base_url, attr(n, "href"));
            }
            g_free(rel);
        }
        for (n = root->children; n; n = n->next)
            if (is(n, "entry", NS_ATOM))
                g_ptr_array_add(f->items, atom_entry(n, base_url));
    } else {
        chan = plain_child(root, "channel");
        if (chan) {
            f->title = clean_title(text_of(plain_child(chan, "title")));
            f->link = absolute(base_url, text_of(plain_child(chan, "link")));
        }
        /* RSS 2.0: los item van dentro de channel; RSS 1.0: al lado */
        for (n = chan ? chan->children : NULL; n; n = n->next)
            if (is(n, "item", NULL))
                g_ptr_array_add(f->items, rss_item(n, base_url));
        for (n = root->children; n; n = n->next)
            if (is(n, "item", NULL))
                g_ptr_array_add(f->items, rss_item(n, base_url));
    }
    if (!f->title)
        f->title = g_strdup(f->link ? f->link : base_url ? base_url : _("Unnamed feed"));
    xmlFreeDoc(doc);
    (void) err;
    return f;
}

/* ---------- descubrir el canal en una página ---------- */

static char *
find_alternate(xmlNodePtr n, const char *base)
{
    for (; n; n = n->next) {
        if (n->type == XML_ELEMENT_NODE && !g_ascii_strcasecmp((const char *) n->name, "link")) {
            char *rel = attr(n, "rel"), *type = attr(n, "type"), *href = attr(n, "href");
            char *r = NULL;
            if (rel && href && type && strstr(rel, "alternate") &&
                (strstr(type, "rss") || strstr(type, "atom") || strstr(type, "rdf")))
                r = absolute(base, g_strdup(href));
            g_free(rel);
            g_free(type);
            g_free(href);
            if (r)
                return r;
        }
        if (n->children) {
            char *r = find_alternate(n->children, base);
            if (r)
                return r;
        }
    }
    return NULL;
}

char *
feed_discover(const char *html, gsize len, const char *base_url)
{
    htmlDocPtr doc;
    char      *r;

    if (!html || !len)
        return NULL;
    doc = htmlReadMemory(html, (int) MIN(len, (gsize) G_MAXINT), base_url, NULL,
                         HTML_PARSE_RECOVER | HTML_PARSE_NOERROR | HTML_PARSE_NOWARNING |
                         HTML_PARSE_NONET);
    if (!doc)
        return NULL;
    r = find_alternate(xmlDocGetRootElement(doc), base_url);
    xmlFreeDoc(doc);
    return r;
}

/* ---------- OPML ---------- */

void
opml_entry_free(OpmlEntry *e)
{
    if (!e)
        return;
    g_free(e->title);
    g_free(e->url);
    g_free(e->site);
    g_free(e);
}

static void
collect_outlines(xmlNodePtr n, GPtrArray *out)
{
    for (; n; n = n->next) {
        if (is(n, "outline", NULL)) {
            char *url = attr(n, "xmlUrl");
            if (url && *url) {
                OpmlEntry *e = g_new0(OpmlEntry, 1);
                e->url = url;
                e->title = attr(n, "title");
                if (!e->title || !*e->title) {
                    g_free(e->title);
                    e->title = attr(n, "text");
                }
                e->site = attr(n, "htmlUrl");
                g_ptr_array_add(out, e);
            } else {
                g_free(url);
            }
        }
        if (n->children)
            collect_outlines(n->children, out);   /* carpetas */
    }
}

GPtrArray *
opml_parse(const char *data, gsize len, GError **err)
{
    xmlDocPtr  doc = xmlReadMemory(data, (int) MIN(len, (gsize) G_MAXINT), NULL, NULL, XML_OPTS);
    xmlNodePtr root;
    GPtrArray *v;

    root = doc ? xmlDocGetRootElement(doc) : NULL;
    if (!root || !is(root, "opml", NULL)) {
        g_set_error(err, FEED_ERROR, 1, _("The file is not an OPML list."));
        if (doc)
            xmlFreeDoc(doc);
        return NULL;
    }
    v = g_ptr_array_new_with_free_func((GDestroyNotify) opml_entry_free);
    collect_outlines(child(root, "body", NULL), v);
    xmlFreeDoc(doc);
    return v;
}

char *
opml_write(GPtrArray *entries, const char *title)
{
    GString *s = g_string_new("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                              "<opml version=\"2.0\">\n  <head>\n");
    char    *t = g_markup_escape_text(title ? title : _("Feeds"), -1);
    guint    i;

    g_string_append_printf(s, "    <title>%s</title>\n  </head>\n  <body>\n", t);
    g_free(t);
    for (i = 0; i < entries->len; i++) {
        OpmlEntry *e = entries->pdata[i];
        char *et = g_markup_escape_text(e->title ? e->title : e->url, -1);
        char *eu = g_markup_escape_text(e->url, -1);
        g_string_append_printf(s, "    <outline type=\"rss\" text=\"%s\" title=\"%s\" "
                                  "xmlUrl=\"%s\"", et, et, eu);
        if (e->site && *e->site) {
            char *es = g_markup_escape_text(e->site, -1);
            g_string_append_printf(s, " htmlUrl=\"%s\"", es);
            g_free(es);
        }
        g_string_append(s, "/>\n");
        g_free(et);
        g_free(eu);
    }
    g_string_append(s, "  </body>\n</opml>\n");
    return g_string_free(s, FALSE);
}
