/* mime.c - artículos de Usenet: encabezados, MIME, fechas y textos
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mime.h"
#include "otternews.h"
#include "i18n.h"

/* ====================================================================
 * Charsets
 * ==================================================================== */

static gboolean
charset_is_auto(const char *cs)
{
    return !cs || !*cs || !g_ascii_strcasecmp(cs, "unknown-8bit") ||
           !g_ascii_strcasecmp(cs, "x-unknown") || !g_ascii_strcasecmp(cs, "us-ascii") ||
           !g_ascii_strcasecmp(cs, "ascii") || !g_ascii_strcasecmp(cs, "default");
}

char *
mime_to_utf8(const char *data, gssize len, const char *charset)
{
    char  *out = NULL, *valid;
    gsize  n;

    if (!data)
        return g_strdup("");
    n = len < 0 ? strlen(data) : (gsize) len;

    if (!charset_is_auto(charset)) {
        char *cs = g_strstrip(g_strdelimit(g_strdup(charset), "\"'", ' '));
        if (!g_ascii_strcasecmp(cs, "utf8") || !g_ascii_strcasecmp(cs, "utf-8")) {
            if (g_utf8_validate(data, n, NULL))
                out = g_strndup(data, n);
        } else {
            /* ISO-8859-1 declarado casi siempre es en realidad Windows-1252 */
            if (!g_ascii_strcasecmp(cs, "iso-8859-1") || !g_ascii_strcasecmp(cs, "latin1")) {
                g_free(cs);
                cs = g_strdup("WINDOWS-1252");
            }
            out = g_convert(data, n, "UTF-8", cs, NULL, NULL, NULL);
        }
        g_free(cs);
    }
    if (!out && g_utf8_validate(data, n, NULL))
        out = g_strndup(data, n);
    if (!out)
        out = g_convert(data, n, "UTF-8", "WINDOWS-1252", NULL, NULL, NULL);
    if (!out)
        out = g_convert(data, n, "UTF-8", "ISO-8859-1", NULL, NULL, NULL);
    if (!out)
        out = g_strndup(data, n);
    /* por las dudas (NUL o restos inválidos): nunca devolver UTF-8 roto */
    valid = g_utf8_make_valid(out, -1);
    g_free(out);
    return valid;
}

/* ====================================================================
 * quoted-printable, base64
 * ==================================================================== */

static int
hexval(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

static GByteArray *
qp_decode(const char *s, gsize len, gboolean qword)
{
    GByteArray *out = g_byte_array_sized_new(len);
    gsize       i = 0;

    while (i < len) {
        guint8 c = (guint8) s[i];
        if (c == '=') {
            if (i + 1 < len && s[i + 1] == '\n') { i += 2; continue; }       /* salto blando */
            if (i + 2 < len && s[i + 1] == '\r' && s[i + 2] == '\n') { i += 3; continue; }
            if (i + 2 < len && hexval(s[i + 1]) >= 0 && hexval(s[i + 2]) >= 0) {
                guint8 v = (guint8) (hexval(s[i + 1]) * 16 + hexval(s[i + 2]));
                g_byte_array_append(out, &v, 1);
                i += 3;
                continue;
            }
            /* "=" con espacios al final de la línea: también salto blando */
            {
                gsize j = i + 1;
                while (j < len && (s[j] == ' ' || s[j] == '\t' || s[j] == '\r'))
                    j++;
                if (j < len && s[j] == '\n') { i = j + 1; continue; }
            }
        }
        if (qword && c == '_')
            c = ' ';
        g_byte_array_append(out, &c, 1);
        i++;
    }
    return out;
}

GBytes *
mime_decode_qp(const char *s, gsize len)
{
    GByteArray *b = qp_decode(s, len, FALSE);
    return g_byte_array_free_to_bytes(b);
}

GBytes *
mime_decode_base64(const char *s, gsize len)
{
    /* g_base64_decode_step ignora lo que no es base64 (saltos de línea…) */
    guchar *out = g_malloc(len * 3 / 4 + 4);
    gint    state = 0;
    guint   save = 0;
    gsize   n = g_base64_decode_step(s, len, out, &state, &save);
    return g_bytes_new_take(out, n);
}

/* ====================================================================
 * RFC 2047
 * ==================================================================== */

char *
mime_decode_words(const char *raw)
{
    char       *s, *p;
    GString    *out;
    GByteArray *pend = NULL;     /* bytes de palabras seguidas en el mismo charset */
    char       *pend_cs = NULL;
    const char *gap = NULL;      /* espacios desde la última palabra codificada */

    if (!raw)
        return g_strdup("");
    s = mime_to_utf8(raw, -1, NULL);
    if (!strstr(s, "=?"))
        return s;

    out = g_string_sized_new(strlen(s));
    p = s;
    while (*p) {
        char *q, *cs_end, *enc_end, *txt_end, *cs;
        char  enc;
        GByteArray *bytes = NULL;

        q = strstr(p, "=?");
        if (!q)
            break;
        cs_end = strchr(q + 2, '?');
        if (!cs_end || !cs_end[1] || cs_end[2] != '?')
            goto literal;
        enc = g_ascii_toupper(cs_end[1]);
        if (enc != 'B' && enc != 'Q')
            goto literal;
        enc_end = cs_end + 2;
        txt_end = strstr(enc_end + 1, "?=");
        if (!txt_end)
            goto literal;
        {
            const char *t;
            for (t = enc_end + 1; t < txt_end; t++)
                if (*t == ' ' || *t == '\t' || *t == '\n')
                    break;
            if (t < txt_end)
                goto literal;   /* una palabra codificada no lleva espacios */
        }
        cs = g_strndup(q + 2, cs_end - (q + 2));
        if (strchr(cs, '*'))          /* RFC 2231: charset*idioma */
            *strchr(cs, '*') = '\0';
        if (enc == 'B') {
            GBytes *b = mime_decode_base64(enc_end + 1, txt_end - (enc_end + 1));
            gsize   n;
            const guint8 *d = g_bytes_get_data(b, &n);
            bytes = g_byte_array_new();
            g_byte_array_append(bytes, d, n);
            g_bytes_unref(b);
        } else {
            bytes = qp_decode(enc_end + 1, txt_end - (enc_end + 1), TRUE);
        }

        {
            /* lo que hay entre la palabra anterior y esta */
            gboolean only_ws = TRUE;
            const char *t;
            for (t = p; t < q; t++)
                if (*t != ' ' && *t != '\t' && *t != '\r' && *t != '\n')
                    only_ws = FALSE;
            if (pend && only_ws && gap) {
                /* se descarta el espacio entre palabras (RFC 2047 §6.2) */
                if (g_ascii_strcasecmp(pend_cs, cs) != 0) {
                    char *u = mime_to_utf8((char *) pend->data, pend->len, pend_cs);
                    g_string_append(out, u);
                    g_free(u);
                    g_byte_array_set_size(pend, 0);
                    g_free(pend_cs);
                    pend_cs = g_strdup(cs);
                }
            } else {
                if (pend) {
                    char *u = mime_to_utf8((char *) pend->data, pend->len, pend_cs);
                    g_string_append(out, u);
                    g_free(u);
                    g_byte_array_free(pend, TRUE);
                    g_free(pend_cs);
                    pend = NULL;
                }
                g_string_append_len(out, p, q - p);
                pend = g_byte_array_new();
                pend_cs = g_strdup(cs);
            }
            g_byte_array_append(pend, bytes->data, bytes->len);
            gap = txt_end + 2;
        }
        g_byte_array_free(bytes, TRUE);
        g_free(cs);
        p = txt_end + 2;
        continue;

literal:
        if (pend) {
            char *u = mime_to_utf8((char *) pend->data, pend->len, pend_cs);
            g_string_append(out, u);
            g_free(u);
            g_byte_array_free(pend, TRUE);
            g_free(pend_cs);
            pend = NULL;
            pend_cs = NULL;
        }
        gap = NULL;
        g_string_append_len(out, p, q + 2 - p);
        p = q + 2;
    }
    if (pend) {
        char *u = mime_to_utf8((char *) pend->data, pend->len, pend_cs);
        g_string_append(out, u);
        g_free(u);
        g_byte_array_free(pend, TRUE);
        g_free(pend_cs);
    }
    g_string_append(out, p);
    g_free(s);
    {
        char *v = g_utf8_make_valid(out->str, -1);
        g_string_free(out, TRUE);
        return v;
    }
}

static gboolean
is_plain_ascii(const char *s)
{
    for (; *s; s++)
        if ((guchar) *s < 0x20 || (guchar) *s > 0x7E)
            return FALSE;
    return TRUE;
}

char *
mime_encode_words(const char *utf8)
{
    GString    *out;
    const char *p, *chunk;

    if (!utf8)
        return g_strdup("");
    if (is_plain_ascii(utf8))
        return g_strdup(utf8);

    out = g_string_new(NULL);
    p = chunk = utf8;
    while (*p) {
        const char *next = g_utf8_next_char(p);
        /* 45 bytes → 60 caracteres base64; con "=?UTF-8?B??=" no pasa de 75 */
        if (next - chunk > 45 && p > chunk) {
            char *b = g_base64_encode((const guchar *) chunk, p - chunk);
            if (out->len)
                g_string_append(out, "\n ");
            g_string_append_printf(out, "=?UTF-8?B?%s?=", b);
            g_free(b);
            chunk = p;
        }
        p = next;
    }
    if (p > chunk) {
        char *b = g_base64_encode((const guchar *) chunk, p - chunk);
        if (out->len)
            g_string_append(out, "\n ");
        g_string_append_printf(out, "=?UTF-8?B?%s?=", b);
        g_free(b);
    }
    return g_string_free(out, FALSE);
}

/* ====================================================================
 * format=flowed
 * ==================================================================== */

char *
mime_unflow(const char *text, gboolean delsp)
{
    char   **lines = g_strsplit(text, "\n", -1);
    GString *out = g_string_new(NULL);
    GString *para = NULL;
    int      para_depth = 0, i;

    for (i = 0; lines[i]; i++) {
        const char *l = lines[i];
        int         depth = 0, n;
        gboolean    sig, flowed;

        while (*l == '>') { depth++; l++; }
        if (*l == ' ')          /* space-stuffing o separador de la cita */
            l++;
        n = strlen(l);
        sig = strcmp(l, "-- ") == 0;
        flowed = !sig && n > 0 && l[n - 1] == ' ';
        if (para && depth != para_depth) {
            int k;
            for (k = 0; k < para_depth; k++) g_string_append_c(out, '>');
            if (para_depth) g_string_append_c(out, ' ');
            g_string_append(out, para->str);
            g_string_append_c(out, '\n');
            g_string_free(para, TRUE);
            para = NULL;
        }
        if (!para) {
            para = g_string_new(NULL);
            para_depth = depth;
        }
        g_string_append_len(para, l, (flowed && delsp) ? n - 1 : n);
        if (!flowed) {
            int k;
            for (k = 0; k < para_depth; k++) g_string_append_c(out, '>');
            if (para_depth) g_string_append_c(out, ' ');
            g_string_append(out, para->str);
            g_string_append_c(out, '\n');
            g_string_free(para, TRUE);
            para = NULL;
        }
    }
    if (para) {
        int k;
        for (k = 0; k < para_depth; k++) g_string_append_c(out, '>');
        if (para_depth) g_string_append_c(out, ' ');
        g_string_append(out, para->str);
        g_string_free(para, TRUE);
    }
    g_strfreev(lines);
    while (out->len && out->str[out->len - 1] == '\n')
        g_string_truncate(out, out->len - 1);
    return g_string_free(out, FALSE);
}

/* ====================================================================
 * Fechas
 * ==================================================================== */

static const char *const months[] = { "jan", "feb", "mar", "apr", "may", "jun",
                                      "jul", "aug", "sep", "oct", "nov", "dec" };
static const char *const months_cap[] = { "Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                          "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };
static const char *const wdays[] = { "Mon", "Tue", "Wed", "Thu", "Fri", "Sat", "Sun" };

static int
zone_offset(const char *z)
{
    static const struct { const char *n; int h; } names[] = {
        { "UT", 0 }, { "UTC", 0 }, { "GMT", 0 }, { "Z", 0 },
        { "EST", -5 }, { "EDT", -4 }, { "CST", -6 }, { "CDT", -5 },
        { "MST", -7 }, { "MDT", -6 }, { "PST", -8 }, { "PDT", -7 },
        { "CET", 1 }, { "CEST", 2 }, { "BST", 1 },
    };
    guint i;

    if (*z == '+' || *z == '-') {
        int sign = *z == '-' ? -1 : 1, v = 0, k;
        z++;
        for (k = 0; k < 4 && g_ascii_isdigit(z[k]); k++)
            v = v * 10 + (z[k] - '0');
        if (k == 2)
            v *= 100;
        else if (k != 4)
            return 0;
        return sign * ((v / 100) * 3600 + (v % 100) * 60);
    }
    for (i = 0; i < G_N_ELEMENTS(names); i++) {
        gsize n = strlen(names[i].n);
        if (!g_ascii_strncasecmp(z, names[i].n, n) && !g_ascii_isalpha(z[n]))
            return names[i].h * 3600;
    }
    return 0;
}

gint64
mime_parse_date(const char *s)
{
    char      **tok;
    GPtrArray  *t;
    int         i, day = 0, mon = -1, year = -1, hh = 0, mm = 0, ss = 0, off = 0;
    gboolean    have_time = FALSE;
    GDateTime  *dt;
    gint64      r;
    char       *c, *q;

    if (!s || !*s)
        return 0;
    /* quitar comentarios (...) y comas */
    c = g_strdup(s);
    for (q = c; *q; q++) {
        if (*q == '(') {
            char *e = strchr(q, ')');
            if (!e) { *q = '\0'; break; }
            memset(q, ' ', e - q + 1);
        } else if (*q == ',' || *q == '\t' || *q == '\r' || *q == '\n') {
            *q = ' ';
        }
    }
    tok = g_strsplit(c, " ", -1);
    t = g_ptr_array_new();
    for (i = 0; tok[i]; i++)
        if (*tok[i])
            g_ptr_array_add(t, tok[i]);

    for (i = 0; i < (int) t->len; i++) {
        const char *w = t->pdata[i];
        int         k;
        if (g_ascii_isalpha(w[0])) {
            for (k = 0; k < 12; k++)
                if (!g_ascii_strncasecmp(w, months[k], 3) && mon < 0) {
                    mon = k;
                    break;
                }
            if (k == 12 && have_time)
                off = zone_offset(w);
        } else if (strchr(w, ':') && !have_time) {
            if (sscanf(w, "%d:%d:%d", &hh, &mm, &ss) >= 2)
                have_time = TRUE;
        } else if ((w[0] == '+' || w[0] == '-') && have_time) {
            off = zone_offset(w);
        } else if (g_ascii_isdigit(w[0])) {
            int v = atoi(w);
            if (!day && v >= 1 && v <= 31 && mon < 0 && year < 0)
                day = v;
            else if (year < 0)
                year = v;
            else if (!day && v >= 1 && v <= 31)
                day = v;
        }
    }
    g_ptr_array_free(t, TRUE);
    g_strfreev(tok);
    g_free(c);

    if (year >= 0 && year < 50)
        year += 2000;
    else if (year >= 50 && year < 1000)
        year += 1900;
    if (!day || mon < 0 || year < 1970 || year > 9999 || hh > 23 || mm > 59 || ss > 60)
        return 0;
    if (ss == 60)
        ss = 59;
    dt = g_date_time_new_utc(year, mon + 1, day, hh, mm, ss);
    if (!dt)
        return 0;
    r = g_date_time_to_unix(dt) - off;
    g_date_time_unref(dt);
    return r;
}

char *
mime_format_date(gint64 t)
{
    GDateTime *dt = g_date_time_new_from_unix_local(t);
    gint64     off = g_date_time_get_utc_offset(dt) / G_USEC_PER_SEC;
    char      *s;

    /* en inglés siempre, sin depender del locale */
    s = g_strdup_printf("%s, %02d %s %04d %02d:%02d:%02d %c%02d%02d",
                        wdays[g_date_time_get_day_of_week(dt) - 1],
                        g_date_time_get_day_of_month(dt),
                        months_cap[g_date_time_get_month(dt) - 1],
                        g_date_time_get_year(dt), g_date_time_get_hour(dt),
                        g_date_time_get_minute(dt), g_date_time_get_second(dt),
                        off < 0 ? '-' : '+', (int) (ABS(off) / 3600),
                        (int) ((ABS(off) % 3600) / 60));
    g_date_time_unref(dt);
    return s;
}

/* ====================================================================
 * Direcciones y asuntos
 * ==================================================================== */

static char *
strip_quotes(char *s)
{
    g_strstrip(s);
    if (s[0] == '"' && strlen(s) >= 2 && s[strlen(s) - 1] == '"') {
        memmove(s, s + 1, strlen(s));
        s[strlen(s) - 1] = '\0';
        g_strstrip(s);
    }
    return s;
}

static char *
local_part(const char *addr)
{
    const char *at = strchr(addr, '@');
    return at && at > addr ? g_strndup(addr, at - addr) : g_strdup(addr);
}

char *
mime_display_name(const char *from)
{
    char *d = g_strstrip(g_strdup(from ? from : "")), *lt, *gt, *lp, *r;

    lt = strrchr(d, '<');
    gt = lt ? strchr(lt, '>') : NULL;
    if (lt && gt) {
        char *name = strip_quotes(g_strndup(d, lt - d));
        if (*name) {
            g_free(d);
            return name;
        }
        g_free(name);
        r = g_strndup(lt + 1, gt - lt - 1);
        lp = local_part(r);
        g_free(r);
        g_free(d);
        return lp;
    }
    lp = strchr(d, '(');
    if (lp && strrchr(d, ')') > lp) {
        char *name = g_strstrip(g_strndup(lp + 1, strrchr(d, ')') - lp - 1));
        if (*name) {
            g_free(d);
            return name;
        }
        g_free(name);
        *lp = '\0';
        g_strstrip(d);
    }
    r = local_part(d);
    if (!*r) {
        g_free(r);
        return d;
    }
    g_free(d);
    return r;
}

char *
mime_address(const char *from)
{
    const char *lt = from ? strrchr(from, '<') : NULL, *gt = lt ? strchr(lt, '>') : NULL;
    char       *d, *p;

    if (lt && gt)
        return g_strndup(lt + 1, gt - lt - 1);
    d = g_strdup(from ? from : "");
    p = strchr(d, '(');
    if (p)
        *p = '\0';
    return g_strstrip(d);
}

/* largo del prefijo "Re: ", "AW: ", "Fwd[2]: " al principio, o 0 */
static gsize
re_prefix(const char *s)
{
    static const char *const w[] = { "re", "aw", "sv", "fwd", "fw", "rv", "rta", "res" };
    const char *p = s;
    guint       i;

    while (*p == ' ' || *p == '\t')
        p++;
    for (i = 0; i < G_N_ELEMENTS(w); i++) {
        gsize n = strlen(w[i]);
        const char *q;
        if (g_ascii_strncasecmp(p, w[i], n) != 0)
            continue;
        q = p + n;
        if (*q == '[') {             /* Re[2]: */
            q++;
            while (g_ascii_isdigit(*q))
                q++;
            if (*q != ']')
                continue;
            q++;
        }
        while (*q == ' ')
            q++;
        if (*q == ':')
            return q + 1 - s;
    }
    return 0;
}

char *
mime_strip_re(const char *subject)
{
    const char *p = subject ? subject : "";
    gsize       n;
    while ((n = re_prefix(p)) > 0)
        p += n;
    return g_strstrip(g_strdup(p));
}

gboolean
mime_is_reply(const char *subject)
{
    return subject && re_prefix(subject) > 0;
}

char **
mime_parse_refs(const char *s)
{
    GPtrArray  *v = g_ptr_array_new();
    const char *p = s;

    while (p && (p = strchr(p, '<'))) {
        const char *e = p + 1;
        while (*e && *e != '>' && *e != '<' && *e != ' ' && *e != '\t' && *e != '\n')
            e++;
        if (*e == '>' && e > p + 1) {
            g_ptr_array_add(v, g_strndup(p, e - p + 1));
            p = e + 1;
        } else {
            p = e;
        }
    }
    g_ptr_array_add(v, NULL);
    return (char **) g_ptr_array_free(v, FALSE);
}

/* ====================================================================
 * Overview
 * ==================================================================== */

Overview *
overview_parse(const char *line, gsize len)
{
    char    **f;
    char     *copy = g_strndup(line, len), *e;
    Overview *o = NULL;
    int       n;

    f = g_strsplit(copy, "\t", 9);
    g_free(copy);
    n = g_strv_length(f);
    if (n < 5)
        goto out;
    o = g_new0(Overview, 1);
    o->number = g_ascii_strtoll(f[0], &e, 10);
    if (e == f[0] || o->number <= 0) {
        g_free(o);
        o = NULL;
        goto out;
    }
    o->subject = g_strstrip(mime_decode_words(f[1]));
    o->from = g_strstrip(mime_decode_words(f[2]));
    o->author = mime_display_name(o->from);
    o->date = mime_parse_date(f[3]);
    o->msgid = g_strstrip(mime_to_utf8(f[4], -1, NULL));
    o->refs = mime_parse_refs(n > 5 ? f[5] : NULL);
    o->bytes = n > 6 ? atoi(f[6]) : 0;
    o->lines = n > 7 ? atoi(f[7]) : 0;
out:
    g_strfreev(f);
    return o;
}

void
overview_free(Overview *o)
{
    if (!o)
        return;
    g_free(o->subject);
    g_free(o->from);
    g_free(o->author);
    g_free(o->msgid);
    g_strfreev(o->refs);
    g_free(o);
}

/* ====================================================================
 * Encabezados y Content-Type
 * ==================================================================== */

static void
header_free(Header *h)
{
    g_free(h->name);
    g_free(h->value);
    g_free(h);
}

/* Encabezados de 'text' (hasta la primera línea vacía, con \n) */
static GPtrArray *
parse_headers(const char *text, gsize len, gsize *body_start)
{
    GPtrArray  *hs = g_ptr_array_new_with_free_func((GDestroyNotify) header_free);
    const char *p = text, *end = text + len;

    while (p < end) {
        const char *nl = memchr(p, '\n', end - p);
        const char *le = nl ? nl : end;
        gsize       ll = le - p;

        if (ll == 0 || (ll == 1 && *p == '\r')) {     /* línea vacía */
            p = nl ? nl + 1 : end;
            break;
        }
        if ((*p == ' ' || *p == '\t') && hs->len) {   /* continuación */
            Header *h = hs->pdata[hs->len - 1];
            char   *raw = g_strndup(p, ll), *u = mime_to_utf8(raw, -1, NULL), *nv;
            g_strchomp(u);
            nv = g_strconcat(h->value, u, NULL);
            g_free(h->value);
            h->value = nv;
            g_free(raw);
            g_free(u);
        } else {
            const char *colon = memchr(p, ':', ll);
            if (colon && colon > p) {
                Header *h = g_new0(Header, 1);
                char   *raw = g_strndup(colon + 1, le - colon - 1);
                h->name = g_strstrip(g_strndup(p, colon - p));
                h->value = g_strstrip(mime_to_utf8(raw, -1, NULL));
                g_free(raw);
                g_ptr_array_add(hs, h);
            }
        }
        p = nl ? nl + 1 : end;
    }
    if (body_start)
        *body_start = p - text;
    return hs;
}

static const char *
hdr_get(GPtrArray *hs, const char *name)
{
    guint i;
    for (i = 0; hs && i < hs->len; i++) {
        Header *h = hs->pdata[i];
        if (!g_ascii_strcasecmp(h->name, name))
            return h->value;
    }
    return NULL;
}

typedef struct {
    char       *type;      /* en minúsculas */
    GHashTable *params;    /* nombre en minúsculas → valor */
} CType;

static void
ctype_free(CType *c)
{
    g_free(c->type);
    g_hash_table_destroy(c->params);
}

static void
ctype_parse(const char *v, CType *c)
{
    GPtrArray  *parts = g_ptr_array_new_with_free_func(g_free);
    GString    *cur = g_string_new(NULL);
    gboolean    quoted = FALSE;
    const char *p;
    guint       i;

    c->params = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    for (p = v ? v : ""; *p; p++) {
        if (*p == '"')
            quoted = !quoted;
        if (*p == ';' && !quoted) {
            g_ptr_array_add(parts, g_string_free(cur, FALSE));
            cur = g_string_new(NULL);
        } else {
            g_string_append_c(cur, *p);
        }
    }
    g_ptr_array_add(parts, g_string_free(cur, FALSE));
    c->type = g_ascii_strdown(g_strstrip((char *) parts->pdata[0]), -1);
    if (!*c->type || !strchr(c->type, '/')) {
        g_free(c->type);
        c->type = g_strdup("text/plain");
    }
    for (i = 1; i < parts->len; i++) {
        char *s = parts->pdata[i], *eq = strchr(s, '=');
        char *k, *val;
        if (!eq)
            continue;
        *eq = '\0';
        k = g_ascii_strdown(g_strstrip(s), -1);
        val = g_strstrip(g_strdup(eq + 1));
        if (val[0] == '"') {
            gsize n = strlen(val);
            memmove(val, val + 1, n);
            if (n >= 2 && val[n - 2] == '"')
                val[n - 2] = '\0';
        }
        if (strchr(k, '*')) {        /* RFC 2231 name*=utf-8''nombre */
            char *star = strchr(k, '*'), *ap = strstr(val, "''");
            *star = '\0';
            if (ap) {
                char *un = g_uri_unescape_string(ap + 2, NULL);
                if (un) {
                    g_free(val);
                    val = un;
                }
            }
        }
        g_hash_table_replace(c->params, k, val);
    }
    g_ptr_array_free(parts, TRUE);
}

/* ====================================================================
 * Cuerpo
 * ==================================================================== */

/* ---------- HTML a texto ----------
 *
 * Sin motor web: alcanza para los artículos en HTML y las entradas de los
 * canales RSS. Párrafos, saltos, listas con «•», citas (<blockquote>) como
 * líneas con «> » (así se ven como citas), <pre> tal cual, imágenes como
 * «[imagen: …]» y, si se piden, los enlaces numerados al final.
 */

typedef struct {
    GString    *out;
    const char *base;
    gboolean    links_on;
    GPtrArray  *links;
    int         bq, pre, skip;
    gboolean    line_start, space;
    char       *href;
    gsize       a_start;
} H2T;

static const struct { const char *n; const char *v; } html_ents[] = {
    { "amp", "&" }, { "lt", "<" }, { "gt", ">" }, { "quot", "\"" }, { "apos", "'" },
    { "nbsp", " " }, { "hellip", "…" }, { "mdash", "—" }, { "ndash", "–" },
    { "lsquo", "‘" }, { "rsquo", "’" }, { "ldquo", "“" }, { "rdquo", "”" },
    { "laquo", "«" }, { "raquo", "»" }, { "copy", "©" }, { "reg", "®" }, { "trade", "™" },
    { "deg", "°" }, { "middot", "·" }, { "bull", "•" }, { "times", "×" }, { "euro", "€" },
    { "iexcl", "¡" }, { "iquest", "¿" }, { "ordf", "ª" }, { "ordm", "º" }, { "micro", "µ" },
    { "aacute", "á" }, { "eacute", "é" }, { "iacute", "í" }, { "oacute", "ó" },
    { "uacute", "ú" }, { "ntilde", "ñ" }, { "uuml", "ü" }, { "Aacute", "Á" },
    { "Eacute", "É" }, { "Iacute", "Í" }, { "Oacute", "Ó" }, { "Uacute", "Ú" },
    { "Ntilde", "Ñ" }, { "Uuml", "Ü" }, { "ccedil", "ç" }, { "agrave", "à" },
    { "egrave", "è" }, { "ouml", "ö" }, { "auml", "ä" }, { "szlig", "ß" },
};

/* Decodifica la entidad en *p (que empieza con '&'); avanza *p */
static void
h2t_entity(const char **p, GString *dst)
{
    const char *s = *p + 1, *semi = strchr(s, ';');
    guint       i;

    if (semi && semi - s <= 10 && semi > s) {
        if (*s == '#') {
            gunichar u = (s[1] == 'x' || s[1] == 'X') ? strtoul(s + 2, NULL, 16)
                                                       : strtoul(s + 1, NULL, 10);
            if (u && g_unichar_validate(u)) {
                g_string_append_unichar(dst, u == 0xA0 ? ' ' : u);
                *p = semi + 1;
                return;
            }
        } else {
            for (i = 0; i < G_N_ELEMENTS(html_ents); i++)
                if ((gsize) (semi - s) == strlen(html_ents[i].n) &&
                    !strncmp(s, html_ents[i].n, semi - s)) {
                    g_string_append(dst, html_ents[i].v);
                    *p = semi + 1;
                    return;
                }
        }
    }
    g_string_append_c(dst, '&');
    *p += 1;
}

static void
h2t_breaks(H2T *h, int n)
{
    int   have = 0;
    gsize i = h->out->len;
    if (!h->out->len)
        return;
    while (i > 0 && h->out->str[i - 1] == '\n' && have < n) {
        have++;
        i--;
    }
    while (have++ < n)
        g_string_append_c(h->out, '\n');
    h->line_start = TRUE;
    h->space = FALSE;
}

static void
h2t_text(H2T *h, const char *t, gsize len)
{
    const char *p = t, *end = t + len;
    while (p < end) {
        char c = *p;
        if (!h->pre && (c == ' ' || c == '\t' || c == '\n' || c == '\r')) {
            if (!h->line_start)
                h->space = TRUE;
            p++;
            continue;
        }
        if (h->pre && c == '\n') {
            g_string_append_c(h->out, '\n');
            h->line_start = TRUE;
            p++;
            continue;
        }
        if (h->line_start) {
            int k;
            for (k = 0; k < h->bq; k++)
                g_string_append(h->out, "> ");
            h->line_start = FALSE;
        } else if (h->space) {
            g_string_append_c(h->out, ' ');
        }
        h->space = FALSE;
        if (c == '&') {
            h2t_entity(&p, h->out);
            continue;
        }
        g_string_append_c(h->out, c);
        p++;
    }
}

static void
h2t_str(H2T *h, const char *s)
{
    h2t_text(h, s, strlen(s));
}

/* Valor de un atributo dentro de la etiqueta (entre '<' y '>'), decodificado */
static char *
h2t_attr(const char *tag, const char *end, const char *name)
{
    const char *p = tag;
    gsize       n = strlen(name);

    while (p < end) {
        if ((p == tag || g_ascii_isspace(p[-1])) && !g_ascii_strncasecmp(p, name, n)) {
            const char *q = p + n;
            while (q < end && g_ascii_isspace(*q))
                q++;
            if (q < end && *q == '=') {
                const char *v, *ve;
                GString    *out = g_string_new(NULL);
                q++;
                while (q < end && g_ascii_isspace(*q))
                    q++;
                if (*q == '"' || *q == '\'') {
                    char quote = *q++;
                    v = q;
                    ve = memchr(v, quote, end - v);
                    if (!ve)
                        ve = end;
                } else {
                    v = q;
                    for (ve = v; ve < end && !g_ascii_isspace(*ve) && *ve != '>'; ve++)
                        ;
                }
                for (q = v; q < ve; ) {
                    if (*q == '&')
                        h2t_entity(&q, out);
                    else
                        g_string_append_c(out, *q++);
                }
                return g_strstrip(g_string_free(out, FALSE));
            }
        }
        p++;
    }
    return NULL;
}

static char *
h2t_absolute(H2T *h, char *url)
{
    char *r;
    if (!url || !*url || !h->base || strstr(url, "://") || !g_ascii_strncasecmp(url, "mailto:", 7))
        return url;
    r = g_uri_resolve_relative(h->base, url, G_URI_FLAGS_NONE, NULL);
    if (!r)
        return url;
    g_free(url);
    return r;
}

static int
h2t_link(H2T *h, char *url)
{
    guint i;
    for (i = 0; i < h->links->len; i++)
        if (!strcmp(h->links->pdata[i], url)) {
            g_free(url);
            return i + 1;
        }
    g_ptr_array_add(h->links, url);
    return h->links->len;
}

static gboolean
tag_is(const char *name, const char *const *list)
{
    for (; *list; list++)
        if (!strcmp(name, *list))
            return TRUE;
    return FALSE;
}

char *
mime_html_to_text(const char *html, const char *base_url)
{
    static const char *const blocks[] = { "p", "div", "h1", "h2", "h3", "h4", "h5", "h6",
        "ul", "ol", "table", "pre", "section", "article", "figure", "header", "footer",
        "dl", "address", "center", "aside", "nav", "main", "details", "summary", NULL };
    static const char *const skips[] = { "script", "style", "head", "title", "noscript",
        "template", "svg", NULL };
    H2T         h = { 0 };
    const char *p = html ? html : "";
    char       *res;

    h.out = g_string_new(NULL);
    h.base = base_url;
    h.links = g_ptr_array_new_with_free_func(g_free);
    h.line_start = TRUE;
    h.links_on = base_url != NULL;

    while (*p) {
        const char *lt = strchr(p, '<'), *gt;
        char        name[16];
        int         k = 0;
        gboolean    closing;
        const char *t;

        if (!lt) {
            if (!h.skip)
                h2t_str(&h, p);
            break;
        }
        if (lt > p && !h.skip)
            h2t_text(&h, p, lt - p);
        if (!strncmp(lt, "<!--", 4)) {
            const char *e = strstr(lt + 4, "-->");
            p = e ? e + 3 : lt + strlen(lt);
            continue;
        }
        if (!strncmp(lt, "<![CDATA[", 9)) {
            const char *e = strstr(lt + 9, "]]>");
            if (!h.skip)
                h2t_text(&h, lt + 9, (e ? e : lt + strlen(lt)) - (lt + 9));
            p = e ? e + 3 : lt + strlen(lt);
            continue;
        }
        gt = strchr(lt, '>');
        if (!gt) {
            if (!h.skip)
                h2t_str(&h, lt);
            break;
        }
        t = lt + 1;
        closing = *t == '/';
        if (closing)
            t++;
        if (!g_ascii_isalpha(*t)) {         /* "<" suelto o <!DOCTYPE>, <?xml> */
            if (*t != '!' && *t != '?' && !h.skip)
                h2t_text(&h, lt, 1), p = lt + 1;
            else
                p = gt + 1;
            continue;
        }
        while (k < 15 && t < gt && (g_ascii_isalnum(*t)))
            name[k++] = g_ascii_tolower(*t++);
        name[k] = '\0';
        p = gt + 1;

        if (tag_is(name, skips)) {
            if (gt[-1] != '/')
                h.skip += closing ? -1 : 1;
            if (h.skip < 0)
                h.skip = 0;
            continue;
        }
        if (h.skip)
            continue;

        if (!strcmp(name, "br")) {
            g_string_append_c(h.out, '\n');
            h.line_start = TRUE;
            h.space = FALSE;
        } else if (!strcmp(name, "blockquote")) {
            h2t_breaks(&h, 2);
            h.bq += closing ? -1 : 1;
            if (h.bq < 0)
                h.bq = 0;
        } else if (!strcmp(name, "pre")) {
            h2t_breaks(&h, 2);
            h.pre += closing ? -1 : 1;
            if (h.pre < 0)
                h.pre = 0;
        } else if (tag_is(name, blocks)) {
            h2t_breaks(&h, 2);
        } else if (!strcmp(name, "li") || !strcmp(name, "dt") || !strcmp(name, "dd") ||
                   !strcmp(name, "tr")) {
            h2t_breaks(&h, 1);
            if (!closing && !strcmp(name, "li"))
                h2t_str(&h, "• ");
        } else if ((!strcmp(name, "td") || !strcmp(name, "th")) && !closing) {
            h.space = !h.line_start;
        } else if (!strcmp(name, "hr")) {
            h2t_breaks(&h, 2);
            h2t_str(&h, "————");
            h2t_breaks(&h, 2);
        } else if (!strcmp(name, "img") && !closing) {
            char *alt = h2t_attr(lt, gt, "alt");
            char *src = h2t_attr(lt, gt, "src");
            char *s = alt && *alt ? g_strdup_printf(_("[image: %s]"), alt) : g_strdup(_("[image]"));
            h.space = !h.line_start;
            h2t_str(&h, s);
            if (h.links_on && src && *src && !g_str_has_prefix(src, "data:")) {
                char *r = g_strdup_printf("[%d]", h2t_link(&h, h2t_absolute(&h, src)));
                h2t_str(&h, r);
                g_free(r);
                src = NULL;
            }
            g_free(s);
            g_free(alt);
            g_free(src);
        } else if (!strcmp(name, "a")) {
            if (!closing) {
                g_free(h.href);
                h.href = h2t_attr(lt, gt, "href");
                h.a_start = h.out->len;
            } else if (h.href) {
                char *txt = g_strstrip(g_strndup(h.out->str + h.a_start,
                                                 h.out->len - h.a_start));
                char *url = h2t_absolute(&h, h.href);
                h.href = NULL;
                /* sin número si el texto ya es la dirección, o es un ancla */
                if (h.links_on && *url && url[0] != '#' && !g_str_has_prefix(url, "javascript:") &&
                    strcmp(txt, url) != 0 && *txt) {
                    char *r = g_strdup_printf("[%d]", h2t_link(&h, url));
                    g_string_append(h.out, r);
                    g_free(r);
                } else {
                    g_free(url);
                }
                g_free(txt);
            }
        }
    }
    g_free(h.href);

    /* sin espacios al final de las líneas ni más de una línea en blanco */
    {
        char   **l = g_strsplit(h.out->str, "\n", -1);
        GString *r = g_string_new(NULL);
        int      i, blank = 0;
        for (i = 0; l[i]; i++) {
            g_strchomp(l[i]);
            if (!*l[i] || !strcmp(l[i], ">")) {
                if (blank++ || !r->len)
                    continue;
            } else {
                blank = 0;
            }
            g_string_append(r, l[i]);
            g_string_append_c(r, '\n');
        }
        g_strfreev(l);
        while (r->len && r->str[r->len - 1] == '\n')
            g_string_truncate(r, r->len - 1);
        if (h.links->len) {
            guint j;
            g_string_append(r, _("\n\nLinks:"));
            for (j = 0; j < h.links->len; j++)
                g_string_append_printf(r, "\n[%u] %s", j + 1, (char *) h.links->pdata[j]);
        }
        res = g_string_free(r, FALSE);
    }
    g_string_free(h.out, TRUE);
    g_ptr_array_free(h.links, TRUE);
    {
        char *v = g_utf8_make_valid(res, -1);
        g_free(res);
        return v;
    }
}

typedef struct {
    GString *text;      /* el primer cuerpo de texto que se encontró */
    gboolean have_text;
    GString *notes;     /* adjuntos que no se muestran */
} Decoded;

static void decode_entity(GPtrArray *hs, const char *body, gsize len, Decoded *d, int depth);

static void
note_part(GPtrArray *hs, const CType *ct, gsize len, Decoded *d)
{
    const char *name = g_hash_table_lookup(ct->params, "name");
    const char *disp = hdr_get(hs, "Content-Disposition");
    char       *fname = NULL, *size;

    if (!name && disp) {
        CType dc;
        ctype_parse(disp, &dc);   /* mismo formato de parámetros */
        fname = g_strdup(g_hash_table_lookup(dc.params, "filename"));
        ctype_free(&dc);
    }
    if (fname) {
        char *dec = mime_decode_words(fname);
        g_free(fname);
        fname = dec;
    } else if (name) {
        fname = mime_decode_words(name);
    }
    size = g_format_size(len * 3 / 4);   /* aprox.: casi siempre va en base64 */
    g_string_append_printf(d->notes, _("[Attachment not shown: %s (%s, %s)]\n"),
                           fname ? fname : _("unnamed"), ct->type, size);
    g_free(size);
    g_free(fname);
}

static void
decode_multipart(const CType *ct, const char *body, gsize len, Decoded *d, int depth)
{
    const char *boundary = g_hash_table_lookup(ct->params, "boundary");
    char       *open, *close;
    const char *p = body, *end = body + len, *part = NULL;
    gsize       blen;
    gboolean    alternative = g_str_equal(ct->type, "multipart/alternative");
    GPtrArray  *parts = g_ptr_array_new();   /* pares inicio, fin */

    if (!boundary || depth > 8) {
        char *u = mime_to_utf8(body, len, NULL);
        if (!d->have_text) {
            g_string_append(d->text, u);
            d->have_text = TRUE;
        }
        g_free(u);
        g_ptr_array_free(parts, TRUE);
        return;
    }
    open = g_strconcat("--", boundary, NULL);
    close = g_strconcat("--", boundary, "--", NULL);
    blen = strlen(open);
    while (p < end) {
        const char *nl = memchr(p, '\n', end - p);
        const char *le = nl ? nl : end;
        gsize       ll = le - p;
        if (ll && p[ll - 1] == '\r')
            ll--;
        if (ll >= blen && !strncmp(p, open, blen)) {
            gboolean is_close = ll >= blen + 2 && !strncmp(p, close, blen + 2);
            if (part) {
                g_ptr_array_add(parts, (gpointer) part);
                /* la parte termina antes del \n que precede al separador */
                g_ptr_array_add(parts, (gpointer) (p > part && p[-1] == '\n' ? p - 1 : p));
            }
            part = is_close ? NULL : (nl ? nl + 1 : end);
            if (is_close)
                break;
        }
        p = nl ? nl + 1 : end;
    }
    if (part) {
        g_ptr_array_add(parts, (gpointer) part);
        g_ptr_array_add(parts, (gpointer) end);
    }

    {
        guint i, pick = G_MAXUINT;
        /* en alternative: el text/plain; si no hay, la primera que sea texto */
        for (i = 0; alternative && i < parts->len; i += 2) {
            const char *s = parts->pdata[i], *e = parts->pdata[i + 1];
            gsize       bs;
            GPtrArray  *hs = parse_headers(s, e - s, &bs);
            CType       c;
            ctype_parse(hdr_get(hs, "Content-Type"), &c);
            if (g_str_equal(c.type, "text/plain") && pick == G_MAXUINT)
                pick = i;
            ctype_free(&c);
            g_ptr_array_free(hs, TRUE);
        }
        for (i = 0; i < parts->len; i += 2) {
            const char *s = parts->pdata[i], *e = parts->pdata[i + 1];
            gsize       bs = 0;
            GPtrArray  *hs;
            if (alternative && pick != G_MAXUINT && i != pick)
                continue;
            hs = parse_headers(s, e - s, &bs);
            decode_entity(hs, s + bs, (e - s) - bs, d, depth + 1);
            g_ptr_array_free(hs, TRUE);
            if (alternative && d->have_text)
                break;
        }
    }
    g_ptr_array_free(parts, TRUE);
    g_free(open);
    g_free(close);
}

static void
decode_entity(GPtrArray *hs, const char *body, gsize len, Decoded *d, int depth)
{
    CType       ct;
    const char *cte = hdr_get(hs, "Content-Transfer-Encoding");
    GBytes     *bytes = NULL;
    const char *data = body;
    gsize       n = len;
    char       *text;
    const char *disp = hdr_get(hs, "Content-Disposition");

    ctype_parse(hdr_get(hs, "Content-Type"), &ct);
    if (g_str_has_prefix(ct.type, "multipart/")) {
        decode_multipart(&ct, body, len, d, depth);
        ctype_free(&ct);
        return;
    }
    if (g_str_equal(ct.type, "message/rfc822") && depth < 8) {
        gsize      bs = 0;
        GPtrArray *inner = parse_headers(body, len, &bs);
        decode_entity(inner, body + bs, len - bs, d, depth + 1);
        g_ptr_array_free(inner, TRUE);
        ctype_free(&ct);
        return;
    }
    if (!g_str_has_prefix(ct.type, "text/") || d->have_text ||
        (disp && !g_ascii_strncasecmp(disp, "attachment", 10) && depth > 0)) {
        note_part(hs, &ct, len, d);
        ctype_free(&ct);
        return;
    }
    if (cte && !g_ascii_strcasecmp(cte, "quoted-printable"))
        bytes = mime_decode_qp(body, len);
    else if (cte && !g_ascii_strcasecmp(cte, "base64"))
        bytes = mime_decode_base64(body, len);
    if (bytes)
        data = g_bytes_get_data(bytes, &n);

    text = mime_to_utf8(data, n, g_hash_table_lookup(ct.params, "charset"));
    {
        /* \r\n → \n */
        char *r = text, *w = text;
        for (; *r; r++)
            if (!(*r == '\r' && r[1] == '\n'))
                *w++ = *r;
        *w = '\0';
    }
    if (g_str_equal(ct.type, "text/html")) {
        /* con Content-Base (las entradas de los canales lo traen) los
         * enlaces van numerados al final */
        const char *base = hdr_get(hs, "Content-Base");
        char       *t = mime_html_to_text(text, base && *base ? base : NULL);
        g_free(text);
        text = t;
    } else {
        const char *fmt = g_hash_table_lookup(ct.params, "format");
        const char *dsp = g_hash_table_lookup(ct.params, "delsp");
        if (fmt && !g_ascii_strcasecmp(fmt, "flowed")) {
            char *t = mime_unflow(text, dsp && !g_ascii_strcasecmp(dsp, "yes"));
            g_free(text);
            text = t;
        }
    }
    g_string_append(d->text, text);
    d->have_text = TRUE;
    g_free(text);
    if (bytes)
        g_bytes_unref(bytes);
    ctype_free(&ct);
}

Article *
article_parse(const char *raw, gsize len)
{
    Article *a = g_new0(Article, 1);
    gsize    bs = 0;
    Decoded  d;

    a->headers = parse_headers(raw, len, &bs);
    d.text = g_string_new(NULL);
    d.notes = g_string_new(NULL);
    d.have_text = FALSE;
    decode_entity(a->headers, raw + bs, len - bs, &d, 0);
    while (d.text->len && (d.text->str[d.text->len - 1] == '\n' ||
                           d.text->str[d.text->len - 1] == ' '))
        g_string_truncate(d.text, d.text->len - 1);
    if (d.notes->len) {
        if (d.text->len)
            g_string_append(d.text, "\n\n");
        g_string_append(d.text, d.notes->str);
        g_string_truncate(d.text, d.text->len - 1);
    }
    a->body = g_string_free(d.text, FALSE);
    g_string_free(d.notes, TRUE);
    return a;
}

void
article_free(Article *a)
{
    if (!a)
        return;
    g_ptr_array_free(a->headers, TRUE);
    g_free(a->body);
    g_free(a);
}

const char *
article_header(const Article *a, const char *name)
{
    return hdr_get(a->headers, name);
}

char *
article_header_decoded(const Article *a, const char *name)
{
    const char *v = hdr_get(a->headers, name);
    return v ? g_strstrip(mime_decode_words(v)) : g_strdup("");
}

/* ====================================================================
 * Responder y publicar
 * ==================================================================== */

static gboolean
is_blank(const char *s)
{
    for (; *s; s++)
        if (!g_ascii_isspace(*s))
            return FALSE;
    return TRUE;
}

/* La línea «Fulano escribió:» de una cita, en el idioma de la plantilla
 * traducida (y también en español e inglés, por las citas viejas) */
gboolean
mime_is_attribution(const char *line)
{
    const char *fmt = _("%s wrote:\n"), *p = strstr(fmt, "%s");
    char       *tail = g_strstrip(g_strdup(p ? p + 2 : fmt));
    gboolean    r = *tail && g_str_has_suffix(line, tail);
    g_free(tail);
    return r || g_str_has_suffix(line, "escribió:") || g_str_has_suffix(line, "wrote:");
}

/* La nota «[Adjunto no mostrado: …]» que se agrega al mostrar un mensaje */
gboolean
mime_is_attachment_note(const char *line)
{
    const char *fmt = _("[Attachment not shown: %s (%s, %s)]\n"), *p = strstr(fmt, "%s");
    size_t      n = p ? (size_t) (p - fmt) : 0;
    return (n && strncmp(line, fmt, n) == 0) || g_str_has_prefix(line, "[Adjunto no mostrado:");
}

char *
mime_quote_reply(const char *author, const char *body)
{
    char   **lines = g_strsplit(body ? body : "", "\n", -1);
    GString *out = g_string_new(NULL);
    int      n = g_strv_length(lines), first = 0, last, i;

    /* sin la firma */
    for (i = n - 1; i >= 0; i--)
        if (!strcmp(lines[i], "-- ")) {
            n = i;
            break;
        }
    last = n - 1;
    while (first <= last && is_blank(lines[first]))
        first++;
    while (last >= first && is_blank(lines[last]))
        last--;
    g_string_append_printf(out, _("%s wrote:\n"), author && *author ? author : _("Someone"));
    for (i = first; i <= last; i++) {
        const char *l = lines[i];
        if (mime_is_attachment_note(l))
            continue;
        if (l[0] == '>')
            g_string_append_printf(out, ">%s\n", l);
        else if (!l[0])
            g_string_append(out, ">\n");
        else
            g_string_append_printf(out, "> %s\n", l);
    }
    g_string_append_c(out, '\n');
    g_strfreev(lines);
    return g_string_free(out, FALSE);
}

char *
mime_wrap_text(const char *text, int width)
{
    char   **lines = g_strsplit(text ? text : "", "\n", -1);
    GString *out = g_string_new(NULL);
    gboolean in_sig = FALSE;
    int      i;

    for (i = 0; lines[i]; i++) {
        const char *l = lines[i];
        if (!strcmp(l, "-- "))
            in_sig = TRUE;
        if (in_sig || l[0] == '>' || g_utf8_strlen(l, -1) <= width) {
            g_string_append(out, l);
        } else {
            /* cortar en espacios; una palabra más larga que el ancho queda entera */
            const char *p = l;
            while (g_utf8_strlen(p, -1) > width) {
                const char *cut = NULL, *q = p;
                int col = 0;
                while (*q && col <= width) {
                    if (*q == ' ')
                        cut = q;
                    q = g_utf8_next_char(q);
                    col++;
                }
                if (!cut || cut == p) {
                    cut = strchr(q, ' ');
                    if (!cut)
                        break;
                }
                g_string_append_len(out, p, cut - p);
                g_string_append_c(out, '\n');
                p = cut + 1;
            }
            g_string_append(out, p);
        }
        if (lines[i + 1])
            g_string_append_c(out, '\n');
    }
    g_strfreev(lines);
    return g_string_free(out, FALSE);
}

static char *
format_from(const char *name, const char *email)
{
    char *n = g_strstrip(g_strdup(name ? name : "")), *e = g_strstrip(g_strdup(email ? email : ""));
    char *r;

    if (!*n) {
        g_free(n);
        return e;
    }
    if (!is_plain_ascii(n)) {
        char *enc = mime_encode_words(n);
        r = g_strdup_printf("%s <%s>", enc, e);
        g_free(enc);
    } else if (strpbrk(n, "()<>@,;:\\\".[]")) {
        GString *q = g_string_new("\"");
        const char *p;
        for (p = n; *p; p++) {
            if (*p == '"' || *p == '\\')
                g_string_append_c(q, '\\');
            g_string_append_c(q, *p);
        }
        g_string_append_c(q, '"');
        r = g_strdup_printf("%s <%s>", q->str, e);
        g_string_free(q, TRUE);
    } else {
        r = g_strdup_printf("%s <%s>", n, e);
    }
    g_free(n);
    g_free(e);
    return r;
}

/* "a, b ,c" → "a,b,c" */
static char *
clean_groups(const char *s)
{
    char   **v = g_strsplit_set(s ? s : "", ", \t", -1);
    GString *out = g_string_new(NULL);
    int      i;
    for (i = 0; v[i]; i++) {
        if (!*v[i])
            continue;
        if (out->len)
            g_string_append_c(out, ',');
        g_string_append(out, v[i]);
    }
    g_strfreev(v);
    return g_string_free(out, FALSE);
}

char *
mime_build_post(const Identity *id, const char *newsgroups, const char *followup_to,
                const char *subject, const char *body, char **refs)
{
    GString *h = g_string_new(NULL);
    char    *s, *groups = clean_groups(newsgroups), *subj;
    guint    nrefs = refs ? g_strv_length(refs) : 0;

    s = format_from(id->name, id->email);
    g_string_append_printf(h, "From: %s\n", s);
    g_free(s);
    g_string_append_printf(h, "Newsgroups: %s\n", groups);
    g_free(groups);
    subj = g_strstrip(g_strdup(subject ? subject : ""));
    s = mime_encode_words(*subj ? subj : _("(no subject)"));
    g_string_append_printf(h, "Subject: %s\n", s);
    g_free(s);
    g_free(subj);
    s = mime_format_date(g_get_real_time() / G_USEC_PER_SEC);
    g_string_append_printf(h, "Date: %s\n", s);
    g_free(s);
    if (nrefs) {
        /* que no crezca sin límite: la primera y las 19 más recientes */
        guint i, from = nrefs > 20 ? nrefs - 19 : 1;
        g_string_append_printf(h, "References: %s", refs[0]);
        for (i = from; i < nrefs; i++)
            g_string_append_printf(h, "\n %s", refs[i]);
        g_string_append_c(h, '\n');
    }
    if (followup_to && *followup_to) {
        char *f = clean_groups(followup_to);
        if (*f)
            g_string_append_printf(h, "Followup-To: %s\n", f);
        g_free(f);
    }
    if (id->organization && *id->organization) {
        s = mime_encode_words(id->organization);
        g_string_append_printf(h, "Organization: %s\n", s);
        g_free(s);
    }
    g_string_append(h, "User-Agent: " OTTER_USER_AGENT "\n"
                       "MIME-Version: 1.0\n"
                       "Content-Type: text/plain; charset=UTF-8\n"
                       "Content-Transfer-Encoding: 8bit\n\n");

    s = g_strdup(body ? body : "");
    {
        char *r = s, *w = s;    /* sin \r */
        for (; *r; r++)
            if (*r != '\r')
                *w++ = *r;
        *w = '\0';
    }
    g_strchomp(s);
    g_string_append(h, s);
    g_free(s);
    if (id->signature && !is_blank(id->signature)) {
        char *sig = g_strchomp(g_strdup(id->signature));
        g_string_append_printf(h, "\n\n-- \n%s", sig);
        g_free(sig);
    }
    g_string_append_c(h, '\n');
    return g_string_free(h, FALSE);
}

/* Para buscar sin importar mayúsculas ni tildes: "Acción" → "accion" */
char *
otter_fold(const char *s)
{
    char       *n = g_utf8_normalize(s ? s : "", -1, G_NORMALIZE_DEFAULT);
    char       *f = g_utf8_casefold(n ? n : "", -1);
    GString    *out = g_string_new(NULL);
    const char *p;
    for (p = f; *p; p = g_utf8_next_char(p)) {
        gunichar c = g_utf8_get_char(p);
        if (g_unichar_type(c) != G_UNICODE_NON_SPACING_MARK)
            g_string_append_unichar(out, c);
    }
    g_free(n);
    g_free(f);
    return g_string_free(out, FALSE);
}
