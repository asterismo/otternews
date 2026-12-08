/* threadview.c - el tema abierto, como conversación o como árbol
 *
 * Todo el tema va en un GtkTextView: cabecera de cada mensaje con fondo
 * suave, cuerpo, citas en colores por nivel (las largas plegadas, con un
 * enlace para verlas) y la firma atenuada. Los enlaces son etiquetas del
 * búfer con una acción asociada.
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <string.h>
#include "threadview.h"
#include "store.h"
#include "sync.h"
#include "mime.h"
#include "feeds.h"
#include "otternews.h"
#include "i18n.h"

#define QUOTE_FOLD   4     /* citas de más de N líneas se pliegan */
#define QUOTE_SHOW   2     /* líneas que se ven de una cita plegada */
#define MAX_DEPTH    12    /* sangría máxima en la vista árbol */

struct _ThreadView {
    GtkWidget       *box, *sw, *view;
    GtkTextBuffer   *buf;
    char            *server, *group, *root, *subject;
    GPtrArray       *tree;       /* TvPost* (dueño), orden del árbol */
    GPtrArray       *chrono;     /* TvPost* (no dueño), orden por fecha */
    ViewMode         mode;
    gboolean         expand_all, mono;
    GHashTable      *articles;   /* msgid → Article* */
    GHashTable      *errors;     /* msgid → texto */
    GHashTable      *expanded;   /* "msgid#n": citas desplegadas a mano */
    GSList          *action_tags;
    int              current;    /* índice en tree, -1 = ninguno */
    ThreadReplyFunc  reply;
    gpointer         reply_data;
    gboolean         scroll_to_new, new_seen;
    guint            render_idle;
    GdkCursor       *hand;
    gboolean         hovering;
    gboolean         feed;       /* un canal RSS: sin «Responder» */
    /* buscar en el tema, como en un navegador */
    gunichar        *find_q;     /* lo buscado, ya sin tildes ni mayúsculas */
    glong            find_len;
    char            *find_fold;  /* lo mismo en UTF-8, para las citas plegadas */
    GArray          *find_hits;  /* pares de int: desde, hasta (offsets) */
    int              find_cur;   /* -1 = ninguna */
    gboolean         find_jump;  /* al dibujar, ir a la primera */
    ThreadFindFunc   find_func;
    gpointer         find_data;
};

/* ====================================================================
 * Utilidades
 * ==================================================================== */

char *
otter_short_date(gint64 t)
{
    static const char *const mes[] = { "ene", "feb", "mar", "abr", "may", "jun",
                                       "jul", "ago", "sep", "oct", "nov", "dic" };
    GDateTime *dt, *now;
    char      *r;
    int        dd;

    if (t <= 0)
        return g_strdup("—");
    dt = g_date_time_new_from_unix_local(t);
    now = g_date_time_new_now_local();
    dd = g_date_time_get_day_of_year(now) - g_date_time_get_day_of_year(dt);
    if (g_date_time_get_year(dt) == g_date_time_get_year(now) && dd == 0)
        r = g_date_time_format(dt, _("today %H:%M"));
    else if (g_date_time_get_year(dt) == g_date_time_get_year(now) && dd == 1)
        r = g_date_time_format(dt, _("yesterday %H:%M"));
    else if (g_date_time_get_year(dt) == g_date_time_get_year(now) ||
             g_date_time_difference(now, dt) < G_TIME_SPAN_DAY * 180)
        r = g_strdup_printf("%d %s %02d:%02d", g_date_time_get_day_of_month(dt),
                            mes[g_date_time_get_month(dt) - 1], g_date_time_get_hour(dt),
                            g_date_time_get_minute(dt));
    else
        r = g_strdup_printf("%d %s %d", g_date_time_get_day_of_month(dt),
                            mes[g_date_time_get_month(dt) - 1], g_date_time_get_year(dt));
    g_date_time_unref(dt);
    g_date_time_unref(now);
    return r;
}

/* Abre una dirección en el navegador. Si GIO no sabe cuál es (sin
 * escritorio configurado), prueba xdg-open y exo-open. */
gboolean
otter_open_uri(GtkWidget *parent, const char *uri, GError **err)
{
    GdkScreen *scr = parent ? gtk_widget_get_screen(parent) : gdk_screen_get_default();
    static const char *const tools[] = { "xdg-open", "exo-open", NULL };
    GError    *e = NULL;
    int        i;

    if (!uri || !*uri)
        return FALSE;
    if (gtk_show_uri(scr, uri, GDK_CURRENT_TIME, &e))
        return TRUE;
    for (i = 0; tools[i]; i++) {
        char *path = g_find_program_in_path(tools[i]);
        if (path) {
            char *argv[] = { path, (char *) uri, NULL };
            gboolean ok = g_spawn_async(NULL, argv, NULL, G_SPAWN_DEFAULT, NULL, NULL, NULL, NULL);
            g_free(path);
            if (ok) {
                g_clear_error(&e);
                return TRUE;
            }
        }
    }
    g_propagate_error(err, e);
    return FALSE;
}

static void
tvpost_free(TvPost *p)
{
    g_free(p->msgid);
    g_free(p->subject);
    g_free(p->from);
    g_free(p->author);
    g_strfreev(p->refs);
    g_free(p->parent_author);
    g_free(p->parent_msgid);
    g_free(p);
}

static gint
cmp_chrono(gconstpointer a, gconstpointer b)
{
    const TvPost *x = *(TvPost **) a, *y = *(TvPost **) b;
    if (x->date != y->date)
        return x->date < y->date ? -1 : 1;
    return x->number < y->number ? -1 : x->number > y->number;
}

/* ====================================================================
 * Etiquetas
 * ==================================================================== */

static void
make_tags(ThreadView *tv)
{
    GtkTextBuffer *b = tv->buf;
    int            i;

    gtk_text_buffer_create_tag(b, "title", "weight", PANGO_WEIGHT_BOLD,
                               "scale", PANGO_SCALE_LARGE, "pixels-above-lines", 4,
                               "left-margin", 10, NULL);
    gtk_text_buffer_create_tag(b, "subtitle", "foreground", "#6B7385",
                               "scale", PANGO_SCALE_SMALL, "pixels-below-lines", 8,
                               "left-margin", 10, NULL);
    gtk_text_buffer_create_tag(b, "head", "paragraph-background", "#E9EDF3",
                               "pixels-above-lines", 10, "pixels-below-lines", 4,
                               "left-margin", 10, "right-margin", 10, NULL);
    gtk_text_buffer_create_tag(b, "head-current", "paragraph-background", "#FBE8C8", NULL);
    gtk_text_buffer_create_tag(b, "author", "weight", PANGO_WEIGHT_BOLD,
                               "foreground", OTTER_NAVY, NULL);
    gtk_text_buffer_create_tag(b, "meta", "foreground", "#6B7385",
                               "scale", PANGO_SCALE_SMALL, NULL);
    gtk_text_buffer_create_tag(b, "new", "foreground", "#D9480F",
                               "weight", PANGO_WEIGHT_BOLD, "scale", PANGO_SCALE_SMALL, NULL);
    gtk_text_buffer_create_tag(b, "link", "foreground", OTTER_RIVER,
                               "underline", PANGO_UNDERLINE_SINGLE, NULL);
    gtk_text_buffer_create_tag(b, "url", "foreground", OTTER_RIVER,
                               "underline", PANGO_UNDERLINE_SINGLE, NULL);
    gtk_text_buffer_create_tag(b, "body", "left-margin", 14, "right-margin", 14,
                               "pixels-below-lines", 1, NULL);
    gtk_text_buffer_create_tag(b, "mono", "family", "Monospace", NULL);
    gtk_text_buffer_create_tag(b, "subject", "foreground", "#6B7385",
                               "style", PANGO_STYLE_ITALIC, "left-margin", 14,
                               "pixels-below-lines", 4, NULL);
    gtk_text_buffer_create_tag(b, "quote1", "foreground", "#3D6E8F", NULL);
    gtk_text_buffer_create_tag(b, "quote2", "foreground", "#7A5C99", NULL);
    gtk_text_buffer_create_tag(b, "quote3", "foreground", "#5E8C4A", NULL);
    gtk_text_buffer_create_tag(b, "fold", "foreground", OTTER_RIVER,
                               "style", PANGO_STYLE_ITALIC, "scale", PANGO_SCALE_SMALL,
                               "pixels-below-lines", 3, NULL);
    gtk_text_buffer_create_tag(b, "sig", "foreground", "#A0A7B4",
                               "scale", PANGO_SCALE_SMALL, NULL);
    gtk_text_buffer_create_tag(b, "pending", "foreground", "#8D99AE",
                               "style", PANGO_STYLE_ITALIC, NULL);
    gtk_text_buffer_create_tag(b, "error", "foreground", OTTER_RED, NULL);
    gtk_text_buffer_create_tag(b, "placeholder", "foreground", "#8D99AE",
                               "justification", GTK_JUSTIFY_CENTER,
                               "pixels-above-lines", 40, NULL);
    for (i = 1; i <= MAX_DEPTH; i++) {
        char name[16];
        g_snprintf(name, sizeof name, "depth%d", i);
        gtk_text_buffer_create_tag(b, name, "left-margin", 14 + i * 22, NULL);
    }
    /* las coincidencias de la búsqueda, como en un navegador */
    gtk_text_buffer_create_tag(b, "find", "background", "#FFE873", NULL);
    gtk_text_buffer_create_tag(b, "find-cur", "background", "#FF9632", NULL);
}

static void
clear_action_tags(ThreadView *tv)
{
    GtkTextTagTable *table = gtk_text_buffer_get_tag_table(tv->buf);
    GSList          *it;
    for (it = tv->action_tags; it; it = it->next)
        gtk_text_tag_table_remove(table, it->data);
    g_slist_free(tv->action_tags);
    tv->action_tags = NULL;
}

/* Etiqueta anónima con una acción: "fold" (clave) o "post" (índice) */
static GtkTextTag *
action_tag(ThreadView *tv, const char *kind, const char *key, int index)
{
    GtkTextTag *t = gtk_text_buffer_create_tag(tv->buf, NULL, NULL);
    g_object_set_data_full(G_OBJECT(t), "ot-kind", g_strdup(kind), g_free);
    g_object_set_data_full(G_OBJECT(t), "ot-key", g_strdup(key), g_free);
    g_object_set_data(G_OBJECT(t), "ot-index", GINT_TO_POINTER(index));
    tv->action_tags = g_slist_prepend(tv->action_tags, t);
    return t;
}

static void
ins(ThreadView *tv, const char *text, ...)
{
    GtkTextIter  end, start;
    int          off;
    va_list      ap;
    const char  *name;

    gtk_text_buffer_get_end_iter(tv->buf, &end);
    off = gtk_text_iter_get_offset(&end);
    gtk_text_buffer_insert(tv->buf, &end, text, -1);
    gtk_text_buffer_get_iter_at_offset(tv->buf, &start, off);
    gtk_text_buffer_get_end_iter(tv->buf, &end);
    va_start(ap, text);
    while ((name = va_arg(ap, const char *)))
        gtk_text_buffer_apply_tag_by_name(tv->buf, name, &start, &end);
    va_end(ap);
}

static void
ins_tag(ThreadView *tv, const char *text, GtkTextTag *tag, const char *name)
{
    GtkTextIter end, start;
    int         off;
    gtk_text_buffer_get_end_iter(tv->buf, &end);
    off = gtk_text_iter_get_offset(&end);
    gtk_text_buffer_insert(tv->buf, &end, text, -1);
    gtk_text_buffer_get_iter_at_offset(tv->buf, &start, off);
    gtk_text_buffer_get_end_iter(tv->buf, &end);
    gtk_text_buffer_apply_tag(tv->buf, tag, &start, &end);
    if (name)
        gtk_text_buffer_apply_tag_by_name(tv->buf, name, &start, &end);
}

/* Inserta una línea marcando las direcciones http(s):// como enlaces */
static void
ins_line(ThreadView *tv, const char *line, const char *t1, const char *t2)
{
    const char *p = line;
    for (;;) {
        const char *u = strstr(p, "http://"), *u2 = strstr(p, "https://"), *e;
        char       *chunk, *url;
        if (!u || (u2 && u2 < u))
            u = u2;
        if (!u)
            break;
        if (u > p) {
            chunk = g_strndup(p, u - p);
            ins(tv, chunk, t1, t2, NULL);
            g_free(chunk);
        }
        for (e = u; *e && !g_ascii_isspace(*e) && *e != '<' && *e != '>' && *e != '"'; e++)
            ;
        /* sin la puntuación del final: "(ver https://x.org/a)." Un ")" se queda
         * si cierra un "(" de la dirección: ".../Saturno_(planeta)" */
        while (e > u && strchr(".,;:!?)]}'", e[-1])) {
            if (e[-1] == ')') {
                int open = 0;
                const char *q;
                for (q = u; q < e - 1; q++)
                    open += *q == '(' ? 1 : *q == ')' ? -1 : 0;
                if (open > 0)
                    break;
            }
            e--;
        }
        url = g_strndup(u, e - u);
        ins_tag(tv, url, action_tag(tv, "url", url, 0), "url");
        if (t1 || t2) {
            GtkTextIter a, b;
            gtk_text_buffer_get_end_iter(tv->buf, &b);
            a = b;
            gtk_text_iter_backward_chars(&a, g_utf8_strlen(url, -1));
            if (t1)
                gtk_text_buffer_apply_tag_by_name(tv->buf, t1, &a, &b);
            if (t2)
                gtk_text_buffer_apply_tag_by_name(tv->buf, t2, &a, &b);
        }
        g_free(url);
        p = e;
    }
    ins(tv, p, t1, t2, NULL);
}

static int
buf_end_offset(ThreadView *tv)
{
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(tv->buf, &end);
    return gtk_text_iter_get_offset(&end);
}

static void
apply_from(ThreadView *tv, int from, const char *name)
{
    GtkTextIter a, b;
    gtk_text_buffer_get_iter_at_offset(tv->buf, &a, from);
    gtk_text_buffer_get_end_iter(tv->buf, &b);
    gtk_text_buffer_apply_tag_by_name(tv->buf, name, &a, &b);
}

/* ====================================================================
 * Dibujo del tema
 * ==================================================================== */

static int
quote_depth(const char *l)
{
    int d = 0;
    for (; *l; l++) {
        if (*l == '>')
            d++;
        else if (*l != ' ')
            break;
    }
    return d;
}

static gboolean
blank(const char *s)
{
    for (; *s; s++)
        if (!g_ascii_isspace(*s))
            return FALSE;
    return TRUE;
}

/* ¿Lo buscado está en una cita? Entonces se muestra desplegada. */
static gboolean
quote_has_match(ThreadView *tv, char **lines, int from, int to)
{
    GString *g;
    char    *f;
    gboolean hit;
    int      i;
    if (!tv->find_fold)
        return FALSE;
    g = g_string_new(NULL);
    for (i = from; i < to; i++) {
        g_string_append(g, lines[i]);
        g_string_append_c(g, '\n');
    }
    f = otter_fold(g->str);
    hit = strstr(f, tv->find_fold) != NULL;
    g_free(f);
    g_string_free(g, TRUE);
    return hit;
}

static void
render_quote(ThreadView *tv, const TvPost *p, char **lines, int from, int to, int seg)
{
    char    *key = g_strdup_printf("%s#%d", p->msgid, seg);
    gboolean by_hand = g_hash_table_contains(tv->expanded, key);
    /* desplegada porque tiene algo de lo buscado: sin «plegar», que no haría nada */
    gboolean by_find = !tv->expand_all && !by_hand && quote_has_match(tv, lines, from, to);
    gboolean open = tv->expand_all || by_hand || by_find;
    int      n = to - from, show = (n > QUOTE_FOLD && !open) ? QUOTE_SHOW : n, i;
    int      body_from = buf_end_offset(tv);

    for (i = from; i < from + show; i++) {
        int d = quote_depth(lines[i]);
        ins_line(tv, lines[i], d % 3 == 1 ? "quote1" : d % 3 == 2 ? "quote2" : "quote3", NULL);
        ins(tv, "\n", NULL);
    }
    if (tv->mono)
        apply_from(tv, body_from, "mono");
    if (n > QUOTE_FOLD && !tv->expand_all && !by_find) {
        char *t = open ? g_strdup(_("▾ fold the quote\n"))
                       : g_strdup_printf(_("▸ %d more lines of quote\n"), n - show);
        ins_tag(tv, t, action_tag(tv, "fold", key, 0), "fold");
        g_free(t);
    }
    g_free(key);
}

static void
render_body(ThreadView *tv, const TvPost *p, const char *body)
{
    char **lines = g_strsplit(body, "\n", -1);
    int    n = g_strv_length(lines), sig = -1, i, seg = 0, start;

    for (i = n - 1; i >= 0; i--)
        if (!strcmp(lines[i], "-- ")) {
            sig = i;
            break;
        }
    {
        int end = sig >= 0 ? sig : n;
        /* sin líneas vacías al principio ni al final */
        start = 0;
        while (start < end && blank(lines[start]))
            start++;
        while (end > start && blank(lines[end - 1]))
            end--;
        i = start;
        while (i < end) {
            if (quote_depth(lines[i]) > 0) {
                int j = i;
                while (j < end && (quote_depth(lines[j]) > 0 ||
                                   (blank(lines[j]) && j + 1 < end && quote_depth(lines[j + 1]) > 0)))
                    j++;
                render_quote(tv, p, lines, i, j, seg++);
                i = j;
            } else {
                int off = buf_end_offset(tv);
                ins_line(tv, lines[i], NULL, NULL);
                ins(tv, "\n", NULL);
                if (tv->mono)
                    apply_from(tv, off, "mono");
                i++;
            }
        }
    }
    if (sig >= 0 && sig + 1 < n) {
        int k, last = n;
        while (last > sig + 1 && blank(lines[last - 1]))
            last--;
        if (last > sig + 1) {
            ins(tv, "-- \n", "sig", NULL);
            for (k = sig + 1; k < last; k++) {
                ins_line(tv, lines[k], "sig", tv->mono ? "mono" : NULL);
                ins(tv, "\n", NULL);
            }
        }
    }
    g_strfreev(lines);
}

static void
render_post(ThreadView *tv, const TvPost *p, int index, gboolean show_parent, gboolean first)
{
    int          from = buf_end_offset(tv), head_from;
    char        *date = otter_short_date(p->date), *t;
    Article     *a = g_hash_table_lookup(tv->articles, p->msgid);
    const char  *err = g_hash_table_lookup(tv->errors, p->msgid);

    head_from = from;
    if (p->is_new)
        ins(tv, _("● new  "), "new", NULL);
    if (tv->mode == VIEW_TREE && p->depth > 0)
        ins(tv, "↳ ", "meta", NULL);
    ins_tag(tv, p->author, action_tag(tv, "post", p->msgid, index), "author");
    t = g_strdup_printf("   %s", date);
    ins(tv, t, "meta", NULL);
    g_free(t);
    if (show_parent && p->parent_author) {
        t = g_strdup_printf(_("   · replies to %s"), p->parent_author);
        ins(tv, t, "meta", NULL);
        g_free(t);
    }
    if (tv->feed) {
        /* una entrada de un canal: no se responde, se abre en el sitio */
        const char *link = a ? article_header(a, "X-Link") : NULL;
        if (link && *link) {
            ins(tv, "      ", NULL);
            ins_tag(tv, _("↗ Open"), action_tag(tv, "url", link, index), "link");
        }
    } else {
        ins(tv, "      ", NULL);
        ins_tag(tv, _("↩ Reply"), action_tag(tv, "reply", p->msgid, index), "link");
    }
    ins(tv, "\n", NULL);
    apply_from(tv, head_from, "head");
    if (index == tv->current)
        apply_from(tv, head_from, "head-current");

    /* el asunto, solo si cambió respecto del tema */
    {
        char *s = mime_strip_re(p->subject);
        if (*s && g_strcmp0(s, tv->subject) != 0) {
            char *line = g_strdup_printf("%s\n", p->subject);
            ins(tv, line, "subject", NULL);
            g_free(line);
        }
        g_free(s);
    }

    {
        int body_from = buf_end_offset(tv);
        if (a)
            render_body(tv, p, a->body);
        else if (err) {
            t = g_strdup_printf(_("Could not download the message: %s\n"), err);
            ins(tv, t, "error", NULL);
            g_free(t);
        } else {
            ins(tv, _("Downloading the message…\n"), "pending", NULL);
        }
        apply_from(tv, body_from, "body");
    }

    if (tv->mode == VIEW_TREE && p->depth > 0) {
        char name[16];
        g_snprintf(name, sizeof name, "depth%d", MIN(p->depth, MAX_DEPTH));
        apply_from(tv, from, name);
    }
    if (p->is_new && !tv->new_seen) {
        /* el primer mensaje nuevo: si no es el primero del tema, ir hasta él */
        tv->new_seen = TRUE;
        if (tv->scroll_to_new && !first) {
            GtkTextIter it;
            gtk_text_buffer_get_iter_at_offset(tv->buf, &it, from);
            gtk_text_buffer_create_mark(tv->buf, "primer-nuevo", &it, TRUE);
        }
    }
    g_free(date);
}

typedef struct {
    GtkAdjustment *adj;
    double         value;
} ScrollKeep;

/* Después de rehacer el texto: volver a donde estaba (cuando GTK ya
 * calculó el alto nuevo) */
static gboolean
restore_scroll(gpointer data)
{
    ScrollKeep *k = data;
    gtk_adjustment_set_value(k->adj, MIN(k->value, gtk_adjustment_get_upper(k->adj) -
                                                   gtk_adjustment_get_page_size(k->adj)));
    g_object_unref(k->adj);
    g_free(k);
    return FALSE;
}

/* ====================================================================
 * Buscar en el tema
 * ==================================================================== */

/* Pasa un texto a minúsculas y sin tildes, carácter por carácter, y anota
 * de qué carácter del original viene cada uno (map puede ser NULL) */
static gunichar *
fold_chars(const char *text, GArray *map, glong *len)
{
    GArray     *out = g_array_new(FALSE, FALSE, sizeof(gunichar));
    const char *p;
    int         src = 0;

    for (p = text; *p; p = g_utf8_next_char(p), src++) {
        gunichar c = g_utf8_get_char(p), dec[G_UNICHAR_MAX_DECOMPOSITION_LENGTH];
        gsize    n = g_unichar_fully_decompose(c, FALSE, dec, G_N_ELEMENTS(dec)), k;
        for (k = 0; k < n; k++) {
            char        u[8], *cf;
            const char *q;
            if (g_unichar_type(dec[k]) == G_UNICODE_NON_SPACING_MARK)
                continue;
            u[g_unichar_to_utf8(dec[k], u)] = 0;
            cf = g_utf8_casefold(u, -1);
            for (q = cf; *q; q = g_utf8_next_char(q)) {
                gunichar f = g_utf8_get_char(q);
                g_array_append_val(out, f);
                if (map)
                    g_array_append_val(map, src);
            }
            g_free(cf);
        }
    }
    *len = out->len;
    return (gunichar *) g_array_free(out, FALSE);
}

static void
find_notify(ThreadView *tv)
{
    if (tv->find_func)
        tv->find_func(tv, tv->find_cur,
                      tv->find_hits ? (int) tv->find_hits->len / 2 : 0, tv->find_data);
}

static void
find_mark_current(ThreadView *tv, gboolean scroll)
{
    GtkTextIter  s, e;
    GtkTextMark *m;
    int         *h;

    gtk_text_buffer_get_bounds(tv->buf, &s, &e);
    gtk_text_buffer_remove_tag_by_name(tv->buf, "find-cur", &s, &e);
    if (tv->find_cur < 0 || !tv->find_hits || !tv->find_hits->len)
        return;
    h = &g_array_index(tv->find_hits, int, tv->find_cur * 2);
    gtk_text_buffer_get_iter_at_offset(tv->buf, &s, h[0]);
    gtk_text_buffer_get_iter_at_offset(tv->buf, &e, h[1]);
    gtk_text_buffer_apply_tag_by_name(tv->buf, "find-cur", &s, &e);
    if (scroll) {
        m = gtk_text_buffer_get_mark(tv->buf, "find-cur");
        if (m)
            gtk_text_buffer_move_mark(tv->buf, m, &s);
        else
            m = gtk_text_buffer_create_mark(tv->buf, "find-cur", &s, TRUE);
        gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(tv->view), m, 0.05, TRUE, 0.0, 0.3);
    }
}

/* Marca todas las coincidencias del texto que se ve */
static void
find_apply(ThreadView *tv)
{
    GtkTextIter  s, e;
    GArray      *map;
    gunichar    *txt;
    glong        n, i;
    char        *slice;
    int          old = tv->find_cur;

    if (tv->find_hits)
        g_array_set_size(tv->find_hits, 0);
    tv->find_cur = -1;
    gtk_text_buffer_get_bounds(tv->buf, &s, &e);
    gtk_text_buffer_remove_tag_by_name(tv->buf, "find", &s, &e);
    gtk_text_buffer_remove_tag_by_name(tv->buf, "find-cur", &s, &e);
    if (!tv->find_q || !tv->find_len || !tv->tree)
        return;
    if (!tv->find_hits)
        tv->find_hits = g_array_new(FALSE, FALSE, sizeof(int));

    /* que se vean por encima de los otros colores */
    {
        GtkTextTagTable *t = gtk_text_buffer_get_tag_table(tv->buf);
        int              top = gtk_text_tag_table_get_size(t) - 1;
        gtk_text_tag_set_priority(gtk_text_tag_table_lookup(t, "find"), top);
        gtk_text_tag_set_priority(gtk_text_tag_table_lookup(t, "find-cur"), top);
    }
    slice = gtk_text_buffer_get_slice(tv->buf, &s, &e, TRUE);
    map = g_array_new(FALSE, FALSE, sizeof(int));
    txt = fold_chars(slice, map, &n);
    for (i = 0; i + tv->find_len <= n; i++) {
        int a, b;
        if (memcmp(txt + i, tv->find_q, tv->find_len * sizeof(gunichar)))
            continue;
        a = g_array_index(map, int, i);
        b = g_array_index(map, int, i + tv->find_len - 1) + 1;
        g_array_append_val(tv->find_hits, a);
        g_array_append_val(tv->find_hits, b);
        gtk_text_buffer_get_iter_at_offset(tv->buf, &s, a);
        gtk_text_buffer_get_iter_at_offset(tv->buf, &e, b);
        gtk_text_buffer_apply_tag_by_name(tv->buf, "find", &s, &e);
        i += tv->find_len - 1;
    }
    g_free(txt);
    g_free(slice);
    g_array_free(map, TRUE);
    if (tv->find_hits->len && old >= 0)
        tv->find_cur = MIN(old, (int) tv->find_hits->len / 2 - 1);
    find_mark_current(tv, FALSE);
}

static void
render(ThreadView *tv)
{
    GtkAdjustment *adj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(tv->sw));
    double         keep = gtk_adjustment_get_value(adj);
    GPtrArray     *order;
    GtkTextIter    s, e;
    GtkTextMark   *m;
    guint          i;
    char          *t;
    gboolean       first_render;

    if (tv->render_idle) {
        g_source_remove(tv->render_idle);
        tv->render_idle = 0;
    }
    if (!tv->tree)
        return;
    m = gtk_text_buffer_get_mark(tv->buf, "primer-nuevo");
    first_render = gtk_text_buffer_get_char_count(tv->buf) == 0 || tv->scroll_to_new;
    if (m)
        gtk_text_buffer_delete_mark(tv->buf, m);
    gtk_text_buffer_get_bounds(tv->buf, &s, &e);
    gtk_text_buffer_delete(tv->buf, &s, &e);
    clear_action_tags(tv);

    ins(tv, tv->subject, "title", NULL);
    ins(tv, "\n", NULL);
    t = tv->feed && tv->tree->len == 1
        ? g_strdup_printf(_("Feed %s\n"), feeds_label(tv->group))
        : g_strdup_printf(tv->feed
                          ? ngettext("%u entry in %s · %s\n", "%u entries in %s · %s\n",
                                     tv->tree->len)
                          : ngettext("%u message in %s · %s\n", "%u messages in %s · %s\n",
                                     tv->tree->len),
                          tv->tree->len, tv->feed ? feeds_label(tv->group) : tv->group,
                          tv->mode == VIEW_TREE ? _("tree view") : _("conversation by date"));
    ins(tv, t, "subtitle", NULL);
    g_free(t);

    order = tv->mode == VIEW_TREE ? tv->tree : tv->chrono;
    tv->new_seen = FALSE;
    for (i = 0; i < order->len; i++) {
        TvPost *p = order->pdata[i];
        guint   idx;
        gboolean show_parent = FALSE;
        for (idx = 0; idx < tv->tree->len; idx++)
            if (tv->tree->pdata[idx] == p)
                break;
        /* en la conversación se aclara a quién responde si no es al anterior */
        if (tv->mode == VIEW_CONVERSATION && p->parent_msgid && i > 0)
            show_parent = g_strcmp0(((TvPost *) order->pdata[i - 1])->msgid, p->parent_msgid) != 0;
        render_post(tv, p, idx, show_parent, i == 0);
    }

    /* el cursor (invisible) al principio: si no, GTK baja hasta él */
    gtk_text_buffer_get_start_iter(tv->buf, &s);
    gtk_text_buffer_place_cursor(tv->buf, &s);
    find_apply(tv);
    m = gtk_text_buffer_get_mark(tv->buf, "primer-nuevo");
    if (tv->find_jump && tv->find_hits && tv->find_hits->len) {
        /* se abrió buscando algo: a la primera coincidencia */
        tv->find_cur = 0;
        tv->scroll_to_new = FALSE;
        find_mark_current(tv, TRUE);
    } else if (tv->scroll_to_new && m) {
        gtk_text_view_scroll_to_mark(GTK_TEXT_VIEW(tv->view), m, 0.0, TRUE, 0.0, 0.0);
    } else if (!first_render) {
        ScrollKeep *k = g_new(ScrollKeep, 1);
        k->adj = g_object_ref(adj);
        k->value = keep;
        gtk_adjustment_set_value(adj, MIN(keep, gtk_adjustment_get_upper(adj) -
                                                gtk_adjustment_get_page_size(adj)));
        g_idle_add_full(G_PRIORITY_LOW, restore_scroll, k, NULL);
    } else {
        gtk_adjustment_set_value(adj, 0);
    }
    tv->find_jump = FALSE;
    find_notify(tv);
}

static gboolean
render_later_cb(gpointer data)
{
    ThreadView *tv = data;
    tv->render_idle = 0;
    render(tv);
    return FALSE;
}

static void
render_later(ThreadView *tv)
{
    if (!tv->render_idle)
        tv->render_idle = g_timeout_add(60, render_later_cb, tv);
}

/* ====================================================================
 * Clics y cursor
 * ==================================================================== */

static GtkTextTag *
action_at(ThreadView *tv, int wx, int wy)
{
    GtkTextIter it;
    GSList     *tags, *l;
    GtkTextTag *found = NULL;
    int         bx, by;

    gtk_text_view_window_to_buffer_coords(GTK_TEXT_VIEW(tv->view), GTK_TEXT_WINDOW_WIDGET,
                                          wx, wy, &bx, &by);
    gtk_text_view_get_iter_at_location(GTK_TEXT_VIEW(tv->view), &it, bx, by);
    tags = gtk_text_iter_get_tags(&it);
    for (l = tags; l && !found; l = l->next)
        if (g_object_get_data(l->data, "ot-kind"))
            found = l->data;
    g_slist_free(tags);
    return found;
}

static void
set_current(ThreadView *tv, int index)
{
    tv->current = index;
}

static gboolean
on_release(GtkWidget *w, GdkEventButton *ev, ThreadView *tv)
{
    GtkTextIter  a, b;
    GtkTextTag  *tag;
    const char  *kind, *key;
    int          index;

    if (ev->button != 1)
        return FALSE;
    if (gtk_text_buffer_get_selection_bounds(tv->buf, &a, &b))
        return FALSE;     /* estaba seleccionando texto */
    tag = action_at(tv, (int) ev->x, (int) ev->y);
    if (!tag)
        return FALSE;
    kind = g_object_get_data(G_OBJECT(tag), "ot-kind");
    key = g_object_get_data(G_OBJECT(tag), "ot-key");
    index = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(tag), "ot-index"));
    tv->scroll_to_new = FALSE;
    if (!strcmp(kind, "fold")) {
        if (!g_hash_table_remove(tv->expanded, key))
            g_hash_table_add(tv->expanded, g_strdup(key));
        render(tv);
    } else if (!strcmp(kind, "post")) {
        set_current(tv, index);
        render(tv);
    } else if (!strcmp(kind, "url")) {
        GError *e = NULL;
        if (!otter_open_uri(tv->view, key, &e)) {
            GtkWidget *d = gtk_message_dialog_new(GTK_WINDOW(gtk_widget_get_toplevel(tv->view)),
                GTK_DIALOG_DESTROY_WITH_PARENT, GTK_MESSAGE_WARNING, GTK_BUTTONS_CLOSE,
                _("Could not open the browser"));
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(d), "%s\n\n%s", key,
                                                     e ? e->message : "");
            gtk_dialog_run(GTK_DIALOG(d));
            gtk_widget_destroy(d);
        }
        g_clear_error(&e);
    } else if (!strcmp(kind, "reply")) {
        set_current(tv, index);
        render(tv);
        if (tv->reply && index >= 0 && index < (int) tv->tree->len)
            tv->reply(tv, tv->tree->pdata[index], tv->reply_data);
    }
    return FALSE;
}

static gboolean
on_motion(GtkWidget *w, GdkEventMotion *ev, ThreadView *tv)
{
    gboolean over = action_at(tv, (int) ev->x, (int) ev->y) != NULL;
    if (over != tv->hovering) {
        GdkWindow *win = gtk_text_view_get_window(GTK_TEXT_VIEW(tv->view), GTK_TEXT_WINDOW_TEXT);
        gdk_window_set_cursor(win, over ? tv->hand : NULL);
        tv->hovering = over;
        if (!over) {
            /* devolver el cursor de texto */
            GdkCursor *c = gdk_cursor_new(GDK_XTERM);
            gdk_window_set_cursor(win, c);
            gdk_cursor_unref(c);
        }
    }
    return FALSE;
}

static gboolean
on_user_scroll(GtkWidget *w, GdkEvent *ev, ThreadView *tv)
{
    tv->scroll_to_new = FALSE;   /* el usuario se movió: no saltar más */
    return FALSE;
}

/* ====================================================================
 * API
 * ==================================================================== */

ThreadView *
threadview_new(void)
{
    ThreadView *tv = g_new0(ThreadView, 1);

    tv->buf = gtk_text_buffer_new(NULL);
    make_tags(tv);
    tv->view = gtk_text_view_new_with_buffer(tv->buf);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(tv->view), FALSE);
    gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv->view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv->view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_pixels_above_lines(GTK_TEXT_VIEW(tv->view), 1);
    tv->sw = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(tv->sw), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_shadow_type(GTK_SCROLLED_WINDOW(tv->sw), GTK_SHADOW_IN);
    gtk_container_add(GTK_CONTAINER(tv->sw), tv->view);
    tv->box = tv->sw;

    tv->articles = g_hash_table_new_full(g_str_hash, g_str_equal, g_free,
                                         (GDestroyNotify) article_free);
    tv->errors = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_free);
    tv->expanded = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    tv->current = -1;
    tv->mode = prefs.view;
    tv->expand_all = prefs.expand_quotes;
    tv->mono = prefs.monospace;
    tv->hand = gdk_cursor_new(GDK_HAND2);

    gtk_widget_add_events(tv->view, GDK_POINTER_MOTION_MASK | GDK_BUTTON_RELEASE_MASK);
    g_signal_connect(tv->view, "button-release-event", G_CALLBACK(on_release), tv);
    g_signal_connect(tv->view, "motion-notify-event", G_CALLBACK(on_motion), tv);
    g_signal_connect(tv->view, "scroll-event", G_CALLBACK(on_user_scroll), tv);
    g_signal_connect(tv->view, "key-press-event", G_CALLBACK(on_user_scroll), tv);
    g_signal_connect(tv->view, "button-press-event", G_CALLBACK(on_user_scroll), tv);
    threadview_clear(tv, NULL);
    return tv;
}

GtkWidget *
threadview_widget(ThreadView *tv)
{
    return tv->box;
}

void
threadview_set_reply_func(ThreadView *tv, ThreadReplyFunc func, gpointer data)
{
    tv->reply = func;
    tv->reply_data = data;
}

static void
reset(ThreadView *tv)
{
    if (tv->render_idle) {
        g_source_remove(tv->render_idle);
        tv->render_idle = 0;
    }
    if (tv->chrono)
        g_ptr_array_free(tv->chrono, TRUE);
    if (tv->tree)
        g_ptr_array_free(tv->tree, TRUE);
    tv->chrono = tv->tree = NULL;
    g_free(tv->server); g_free(tv->group); g_free(tv->root); g_free(tv->subject);
    tv->server = tv->group = tv->root = tv->subject = NULL;
    g_hash_table_remove_all(tv->articles);
    g_hash_table_remove_all(tv->errors);
    g_hash_table_remove_all(tv->expanded);
    tv->current = -1;
}

void
threadview_clear(ThreadView *tv, const char *message)
{
    GtkTextIter s, e;
    GtkTextMark *m;

    reset(tv);
    m = gtk_text_buffer_get_mark(tv->buf, "primer-nuevo");
    if (m)
        gtk_text_buffer_delete_mark(tv->buf, m);
    gtk_text_buffer_get_bounds(tv->buf, &s, &e);
    gtk_text_buffer_delete(tv->buf, &s, &e);
    clear_action_tags(tv);
    if (tv->find_hits)
        g_array_set_size(tv->find_hits, 0);
    tv->find_cur = -1;
    if (message)
        ins(tv, message, "placeholder", NULL);
    find_notify(tv);
}

static void
load_article(ThreadView *tv, const char *msgid)
{
    GBytes *b = store_load_article(tv->server, msgid);
    if (b) {
        gsize       len;
        const char *d = g_bytes_get_data(b, &len);
        g_hash_table_replace(tv->articles, g_strdup(msgid), article_parse(d, len));
        g_hash_table_remove(tv->errors, msgid);
        g_bytes_unref(b);
    }
}

/* Copia los mensajes del tema. Un mensaje es nuevo si está en 'is_new' o
 * si ya estaba marcado como nuevo en 'was_new'. */
static void
build_posts(ThreadView *tv, const Topic *t, GHashTable *is_new, GHashTable *was_new)
{
    guint i;

    tv->tree = g_ptr_array_new_with_free_func((GDestroyNotify) tvpost_free);
    for (i = 0; i < t->tree->len; i++) {
        TPost  *tp = t->tree->pdata[i];
        TvPost *p = g_new0(TvPost, 1);
        p->number = tp->ov->number;
        p->msgid = g_strdup(tp->ov->msgid);
        p->subject = g_strdup(tp->ov->subject);
        p->from = g_strdup(tp->ov->from);
        p->author = g_strdup(tp->ov->author);
        p->date = tp->ov->date;
        p->refs = g_strdupv(tp->ov->refs);
        p->depth = tp->depth;
        if (tp->parent) {
            p->parent_author = g_strdup(tp->parent->author);
            p->parent_msgid = g_strdup(tp->parent->msgid);
        }
        p->is_new = (is_new && g_hash_table_contains(is_new, p->msgid)) ||
                    (was_new && g_hash_table_contains(was_new, p->msgid));
        g_ptr_array_add(tv->tree, p);
    }
    tv->chrono = g_ptr_array_sized_new(tv->tree->len);
    for (i = 0; i < tv->tree->len; i++)
        g_ptr_array_add(tv->chrono, tv->tree->pdata[i]);
    g_ptr_array_sort(tv->chrono, cmp_chrono);

    /* lo que está en caché se muestra ya; lo demás se pide, en orden de lectura */
    for (i = 0; i < tv->chrono->len; i++) {
        TvPost *p = tv->chrono->pdata[i];
        if (g_hash_table_contains(tv->articles, p->msgid))
            continue;
        load_article(tv, p->msgid);
        if (!g_hash_table_contains(tv->articles, p->msgid))
            sync_article(tv->server, tv->group, p->msgid, p->number);
    }
}

void
threadview_show(ThreadView *tv, const char *server_id, const char *group, const Topic *t,
                GHashTable *is_new)
{
    guint i;

    reset(tv);
    tv->server = g_strdup(server_id);
    tv->group = g_strdup(group);
    tv->feed = !g_strcmp0(server_id, OTTER_FEEDS_ID);
    tv->root = g_strdup(t->root_id);
    tv->subject = g_strdup(t->subject);
    build_posts(tv, t, is_new, NULL);
    /* bajar hasta el primer mensaje nuevo (si no es el primero del tema) */
    tv->scroll_to_new = FALSE;
    for (i = 0; i < tv->tree->len; i++)
        tv->scroll_to_new |= ((TvPost *) tv->tree->pdata[i])->is_new;
    tv->current = -1;
    tv->find_cur = -1;
    tv->find_jump = tv->find_q != NULL;
    gtk_text_buffer_set_text(tv->buf, "", 0);
    render(tv);
}

void
threadview_update(ThreadView *tv, const Topic *t, GHashTable *is_new)
{
    GHashTable *was_new;
    char       *cur = NULL;
    guint       i;

    if (!tv->tree || g_strcmp0(t->root_id, tv->root) != 0)
        return;
    was_new = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
    for (i = 0; i < tv->tree->len; i++) {
        TvPost *p = tv->tree->pdata[i];
        if (p->is_new)
            g_hash_table_add(was_new, g_strdup(p->msgid));
        if ((int) i == tv->current)
            cur = g_strdup(p->msgid);
    }
    g_ptr_array_free(tv->chrono, TRUE);
    g_ptr_array_free(tv->tree, TRUE);
    build_posts(tv, t, is_new, was_new);
    tv->current = -1;
    for (i = 0; cur && i < tv->tree->len; i++)
        if (!strcmp(((TvPost *) tv->tree->pdata[i])->msgid, cur))
            tv->current = i;
    g_free(cur);
    g_hash_table_destroy(was_new);
    tv->scroll_to_new = FALSE;
    render(tv);
}

const char *
threadview_root(ThreadView *tv)
{
    return tv->root;
}

const char *
threadview_server(ThreadView *tv)
{
    return tv->server;
}

void
threadview_set_mode(ThreadView *tv, ViewMode mode)
{
    if (tv->mode == mode)
        return;
    tv->mode = mode;
    tv->scroll_to_new = FALSE;
    if (tv->tree)
        render(tv);
}

void
threadview_set_expand_quotes(ThreadView *tv, gboolean on)
{
    tv->expand_all = on;
    if (tv->tree)
        render(tv);
}

void
threadview_set_monospace(ThreadView *tv, gboolean on)
{
    tv->mono = on;
    if (tv->tree)
        render(tv);
}

void
threadview_article_event(ThreadView *tv, const char *server_id, const char *msgid,
                         gboolean ok, const char *error)
{
    guint i;
    if (!tv->tree || g_strcmp0(server_id, tv->server) != 0 || !msgid)
        return;
    for (i = 0; i < tv->tree->len; i++)
        if (!strcmp(((TvPost *) tv->tree->pdata[i])->msgid, msgid))
            break;
    if (i == tv->tree->len)
        return;
    if (ok)
        load_article(tv, msgid);
    else
        g_hash_table_replace(tv->errors, g_strdup(msgid), g_strdup(error ? error : "error"));
    render_later(tv);
}

const TvPost *
threadview_current(ThreadView *tv)
{
    if (!tv->tree || !tv->tree->len)
        return NULL;
    if (tv->current >= 0 && tv->current < (int) tv->tree->len)
        return tv->tree->pdata[tv->current];
    return tv->chrono->pdata[tv->chrono->len - 1];
}

const char *
threadview_body(ThreadView *tv, const char *msgid)
{
    Article *a = g_hash_table_lookup(tv->articles, msgid);
    return a ? a->body : NULL;
}

const char *
threadview_header(ThreadView *tv, const char *msgid, const char *name)
{
    Article *a = g_hash_table_lookup(tv->articles, msgid);
    return a ? article_header(a, name) : NULL;
}

/* ====================================================================
 * Buscar en el tema (API)
 * ==================================================================== */

void
threadview_set_find_func(ThreadView *tv, ThreadFindFunc func, gpointer data)
{
    tv->find_func = func;
    tv->find_data = data;
}

void
threadview_find(ThreadView *tv, const char *query)
{
    char *q = g_strstrip(g_strdup(query ? query : ""));
    g_free(tv->find_q);
    g_free(tv->find_fold);
    tv->find_q = NULL;
    tv->find_fold = NULL;
    tv->find_len = 0;
    if (*q) {
        tv->find_q = fold_chars(q, NULL, &tv->find_len);
        tv->find_fold = otter_fold(q);
        if (!tv->find_len) {
            g_free(tv->find_q);
            tv->find_q = NULL;
        }
    }
    g_free(q);
    tv->find_cur = -1;
    if (!tv->tree) {
        find_notify(tv);
        return;
    }
    /* se vuelve a dibujar por si hay que desplegar citas */
    tv->find_jump = tv->find_q != NULL;
    tv->scroll_to_new = FALSE;
    render(tv);
}

void
threadview_find_step(ThreadView *tv, int dir)
{
    int n = tv->find_hits ? (int) tv->find_hits->len / 2 : 0;
    if (!n)
        return;
    if (tv->find_cur < 0)
        tv->find_cur = dir > 0 ? 0 : n - 1;
    else
        tv->find_cur = (tv->find_cur + dir + n) % n;   /* da la vuelta, como un navegador */
    find_mark_current(tv, TRUE);
    find_notify(tv);
}
