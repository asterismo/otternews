/* mime.h - artículos de Usenet: encabezados, MIME, fechas y textos
 *
 * Todo lo que sale de acá está en UTF-8 válido, venga en el charset que
 * venga (y si el artículo no lo declara, se prueba UTF-8 y si no
 * Windows-1252, lo habitual en Usenet).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_MIME_H
#define OTTERNEWS_MIME_H

#include <glib.h>

/* Bytes en 'charset' (o NULL: detectar) a UTF-8 válido. len -1 = hasta \0 */
char      *mime_to_utf8(const char *data, gssize len, const char *charset);

/* RFC 2047: "=?UTF-8?B?...?=" a UTF-8. El valor puede traer 8 bits sueltos. */
char      *mime_decode_words(const char *raw);
/* UTF-8 a palabras codificadas (solo si hace falta), plegadas con "\n " */
char      *mime_encode_words(const char *utf8);

/* quoted-printable y base64 a bytes */
GBytes    *mime_decode_qp(const char *s, gsize len);
GBytes    *mime_decode_base64(const char *s, gsize len);

/* HTML a texto plano. Con base_url, los enlaces y las imágenes van
 * numerados («texto[1]») y listados al final, con direcciones absolutas. */
char      *mime_html_to_text(const char *html, const char *base_url);

/* RFC 3676: deshace format=flowed */
char      *mime_unflow(const char *text, gboolean delsp);

/* Fechas RFC 5322 (como vienen en Usenet: con errores). Segundos Unix, 0 si no */
gint64     mime_parse_date(const char *s);
char      *mime_format_date(gint64 t);           /* para el encabezado Date: */

/* "Ana <ana@x>" → "Ana"; "ana@x (Ana)" → "Ana"; "ana@x" → "ana" */
char      *mime_display_name(const char *from);
/* "Ana <ana@x>" → "ana@x" */
char      *mime_address(const char *from);

/* "Re: Re: Fwd: hola" → "hola" */
char      *mime_strip_re(const char *subject);
gboolean   mime_is_reply(const char *subject);

/* Message-IDs de un References: (o de In-Reply-To:). Vector terminado en NULL */
char     **mime_parse_refs(const char *s);

/* ---------- líneas de OVER/XOVER ---------- */

typedef struct {
    gint64   number;
    char    *subject;     /* decodificado */
    char    *from;        /* decodificado */
    char    *author;      /* nombre para mostrar */
    gint64   date;        /* segundos Unix */
    char    *msgid;
    char   **refs;        /* NULL-terminated, puede estar vacío */
    gint     bytes, lines;
} Overview;

Overview  *overview_parse(const char *line, gsize len);
void       overview_free(Overview *o);

/* ---------- artículos ---------- */

typedef struct {
    char *name;
    char *value;          /* crudo, desplegado (unfolded), en UTF-8 */
} Header;

typedef struct {
    GPtrArray *headers;   /* Header* */
    char      *body;      /* cuerpo decodificado a texto UTF-8, con \n */
} Article;

Article    *article_parse(const char *raw, gsize len);
void        article_free(Article *a);
const char *article_header(const Article *a, const char *name);   /* o NULL */
char       *article_header_decoded(const Article *a, const char *name); /* o "" */

/* ---------- respuestas y publicación ---------- */

/* Cita del artículo para empezar una respuesta: "Ana escribió:\n> ..." */
char       *mime_quote_reply(const char *author, const char *body);
gboolean    mime_is_attribution(const char *line);
gboolean    mime_is_attachment_note(const char *line);

/* Ajusta a 'width' columnas los párrafos propios (las citas no se tocan) */
char       *mime_wrap_text(const char *text, int width);

typedef struct {
    const char *name, *email, *organization, *signature;
} Identity;

/* Arma el artículo (encabezados + línea vacía + cuerpo) con \n. El
 * Message-ID lo pone el servidor. refs puede ser NULL. */
char       *mime_build_post(const Identity *id, const char *newsgroups,
                            const char *followup_to, const char *subject,
                            const char *body, char **refs);

/* Minúsculas y sin tildes, para buscar: "Acción" → "accion" */
char *otter_fold(const char *s);

#endif
