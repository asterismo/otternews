/* make-icons.c - genera el ícono de OtterNews en todos los tamaños
 *
 *   make icons      (o: tools/make-icons data/icons)
 *
 * Una nutria que flota de espaldas en el río, leyendo el diario, de noche.
 *
 *  - Todos los tamaños son pixel art, como LynxView y RhinoChat: dibujado
 *    acá abajo como texto (cada letra es un color de la paleta y "." es
 *    transparente). 16 px tiene su propio dibujo; el de 24 se usa en el
 *    resto, agrandado sin suavizar (×2 en 48 y 64, ×5 en 128, ×10 en 256,
 *    centrado), recortando el borde en 22. El SVG escalable es el de 24.
 *  - Aparte, una versión vectorial (data/icons/vectorial/, no se instala)
 *    hecha con las formas de la tabla 'otter', para usos grandes.
 *
 * Copyright (C) 2026 Sculptor Astro Soft. Logo: CC BY-SA 4.0
 * El programa: GNU GPL v3 o posterior.
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <cairo.h>
#include <glib.h>
#include <glib/gstdio.h>

/* ====================================================================
 * Pixel art
 * ==================================================================== */

typedef struct { char c; const char *rgb; } Pal;

static const Pal pal[] = {
    { 'b', "#2B2D42" },   /* fondo (el de la familia) */
    { 'o', "#9C6644" },   /* pelaje */
    { 'd', "#6F4518" },   /* pelaje oscuro: orejas, sombra */
    { 'c', "#EAD7C0" },   /* hocico claro */
    { 'k', "#16171F" },   /* ojos y nariz */
    { 'W', "#FFFFFF" },   /* brillo de los ojos */
    { 'w', "#FDFBF7" },   /* papel del diario */
    { 'g', "#8D99AE" },   /* renglones */
    { 'r', "#E63946" },   /* titular */
    { 'y', "#FF9F1C" },   /* foto del diario */
    { 'l', "#457B9D" },   /* agua */
    { 'L', "#A8DADC" },   /* espuma */
    { 's', "#FFE8A3" },   /* estrellas */
};

static const char *const px16[] = {
    ".bbbbbbbbbbbbbb.",
    "bbbbbbbbbbbbbbbs",
    "bbbboooooooobbbb",
    "bdoooooooooooodb",
    "boookooooookooob",
    "WoooccckkcccoooW",
    "bbooccccccccoobb",
    "bboowwwwwwwwoobb",
    "bbwwrrrrwrrrwwbb",
    "bbwwwwwwwwwwwwbb",
    "bbwggggwwyyyywbb",
    "bbwggggwwyyyywbb",
    "LLLLwwwwwwwwLLLL",
    "llllLLLLLLLLllll",
    "llllllllllllllll",
    ".llllllllllllll.",
};

static const char *const px24[] = {
    "..bbbbbbbbbbbbbbbbbbbb..",
    ".bbbbbbbbbbbbbbbbbbbsbb.",
    "bbsbbbbbbbbbbbbbbbbbbbbb",
    "bbbbbbbbbbbbbbbbbbbbbbbb",
    "bbbbbboooooooooooobbbbbb",
    "bbddooooooooooooooooddbb",
    "bbboooooooooooooooooobbb",
    "bboooooWkooooooWkooooobb",
    "bboooookkooooookkooooobb",
    "bWoooccccckkkkcccccoooWb",
    "WbooccccccckkcccccccoobW",
    "bbboccccccccccccccccobbb",
    "bbbbboooooooooooooobbbbb",
    "bbbooowwwwwwwwwwwwooobbb",
    "bbbwoowwwwwwwwwwwwoowbbb",
    "bbbwwrrrrrrrwrrrrrrwwbbb",
    "bbbwwrrrrrrrwrrrrrrwwbbb",
    "bbbwwwwwwwwwwwwwwwwwwbbb",
    "bbbwwggggggwwyyyyyywwbbb",
    "bbbwwggggggwwyyyyyywwbbb",
    "LLLLwwggggwwwyyyyyywLLLL",
    "lLLLLLLwwwwwwwwwwLLLLLLl",
    ".llllLLLLllllllLLLLllll.",
    "..llllllllllllllllllll..",
};

static const char *
pal_rgb(char c)
{
    guint i;
    for (i = 0; i < G_N_ELEMENTS(pal); i++)
        if (pal[i].c == c)
            return pal[i].rgb;
    return NULL;
}

static void
set_hex(cairo_t *cr, const char *hex, double alpha)
{
    unsigned v = strtoul(hex + 1, NULL, 16);
    cairo_set_source_rgba(cr, ((v >> 16) & 255) / 255.0, ((v >> 8) & 255) / 255.0,
                          (v & 255) / 255.0, alpha);
}

static void
check_grid(const char *const *rows, int n)
{
    int y;
    for (y = 0; y < n; y++) {
        const char *r = rows[y];
        if ((int) strlen(r) != n) {
            fprintf(stderr, "fila %d del dibujo de %d: largo %zu\n", y, n, strlen(r));
            exit(1);
        }
        for (; *r; r++)
            if (*r != '.' && !pal_rgb(*r)) {
                fprintf(stderr, "color desconocido '%c' en la fila %d\n", *r, y);
                exit(1);
            }
    }
}

static void
pixel_png(const char *const *rows, int n, int scale, const char *path)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, n * scale, n * scale);
    cairo_t         *cr = cairo_create(s);
    int              x, y;

    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++) {
            const char *c = pal_rgb(rows[y][x]);
            if (!c)
                continue;
            set_hex(cr, c, 1);
            cairo_rectangle(cr, x * scale, y * scale, scale, scale);
            cairo_fill(cr);
        }
    cairo_destroy(cr);
    if (cairo_surface_write_to_png(s, path) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "no se pudo escribir %s\n", path);
        exit(1);
    }
    cairo_surface_destroy(s);
}

/* El dibujo de n×n en un lienzo de size×size, centrado y sin agrandar:
 * con margen transparente si sobra lugar, recortando el borde si falta
 * (y entonces se vacían las esquinas, para que siga redondeado). */
static void
pixel_png_framed(const char *const *rows, int n, int size, const char *path)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t         *cr = cairo_create(s);
    int              k = size >= n ? size / n : 1;      /* agrandado entero */
    int              off = (size - n * k) / 2, x, y;

    for (y = 0; y < n; y++)
        for (x = 0; x < n; x++) {
            const char *c = pal_rgb(rows[y][x]);
            int         X = x * k + off, Y = y * k + off;
            if (!c || X < 0 || Y < 0 || X >= size || Y >= size)
                continue;
            if (size < n && (X == 0 || X == size - 1) && (Y == 0 || Y == size - 1))
                continue;
            set_hex(cr, c, 1);
            cairo_rectangle(cr, X, Y, k, k);
            cairo_fill(cr);
        }
    cairo_destroy(cr);
    if (cairo_surface_write_to_png(s, path) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "no se pudo escribir %s\n", path);
        exit(1);
    }
    cairo_surface_destroy(s);
}

static void
pixel_svg(const char *const *rows, int n, const char *path)
{
    FILE *f = fopen(path, "w");
    int   x, y;
    if (!f) {
        perror(path);
        exit(1);
    }
    fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"%d\" height=\"%d\" "
               "viewBox=\"0 0 %d %d\" shape-rendering=\"crispEdges\">\n"
               "<!-- OtterNews (pixel art %dx%d): logo original (Sculptor Astro Soft), "
               "CC BY-SA 4.0 -->\n", n * 8, n * 8, n, n, n, n);
    for (y = 0; y < n; y++)
        for (x = 0; x < n; ) {      /* junta los píxeles iguales seguidos */
            char c = rows[y][x];
            int  x0 = x;
            while (x < n && rows[y][x] == c)
                x++;
            if (c != '.')
                fprintf(f, "<rect x=\"%d\" y=\"%d\" width=\"%d\" height=\"1\" fill=\"%s\"/>\n",
                        x0, y, x - x0, pal_rgb(c));
        }
    fprintf(f, "</svg>\n");
    fclose(f);
}

/* ====================================================================
 * Vectorial (lienzo de 128 × 128)
 * ==================================================================== */

typedef enum { RRECT, CIRCLE, ELLIPSE, PATH } Kind;

typedef struct {
    Kind        kind;
    const char *fill;      /* NULL: sin relleno */
    const char *stroke;    /* NULL: sin trazo */
    double      width;
    gboolean    clip;      /* recortado al fondo redondeado */
    double      a, b, c, d, e;  /* RRECT x y w h r · CIRCLE cx cy r · ELLIPSE cx cy rx ry */
    const char *d_path;    /* PATH: M L Q C Z absolutos */
} Shape;

static const Shape otter[] = {
    /* cielo de noche */
    { RRECT,   "#2B2D42", NULL, 0, FALSE, 4, 4, 120, 120, 30, NULL },
    { CIRCLE,  "#FFE8A3", NULL, 0, FALSE, 24, 24, 1.9, 0, 0, NULL },
    { CIRCLE,  "#FFE8A3", NULL, 0, FALSE, 106, 21, 1.6, 0, 0, NULL },
    { CIRCLE,  "#FFE8A3", NULL, 0, FALSE, 113, 45, 1.2, 0, 0, NULL },
    { CIRCLE,  "#FFE8A3", NULL, 0, FALSE, 15, 50, 1.3, 0, 0, NULL },
    { CIRCLE,  "#FFE8A3", NULL, 0, FALSE, 96, 11, 1.0, 0, 0, NULL },
    /* cuerpo (abajo del diario) */
    { ELLIPSE, "#9C6644", NULL, 0, TRUE, 64, 100, 38, 24, 0, NULL },
    /* orejas */
    { CIRCLE,  "#9C6644", NULL, 0, FALSE, 32.5, 43, 7, 0, 0, NULL },
    { CIRCLE,  "#6F4518", NULL, 0, FALSE, 32.5, 43, 3.4, 0, 0, NULL },
    { CIRCLE,  "#9C6644", NULL, 0, FALSE, 95.5, 43, 7, 0, 0, NULL },
    { CIRCLE,  "#6F4518", NULL, 0, FALSE, 95.5, 43, 3.4, 0, 0, NULL },
    /* cabeza: ancha y chata, como la de una nutria */
    { ELLIPSE, "#9C6644", NULL, 0, FALSE, 64, 57, 35, 26, 0, NULL },
    { PATH,    "#EAD7C0", NULL, 0, FALSE, 0, 0, 0, 0, 0,
      "M37 66 Q38 54 52 56 Q64 50 76 56 Q90 54 91 66 Q90 81 64 82 Q38 81 37 66 Z" },
    /* ojos */
    { CIRCLE,  "#16171F", NULL, 0, FALSE, 50, 47.5, 4.2, 0, 0, NULL },
    { CIRCLE,  "#FFFFFF", NULL, 0, FALSE, 51.5, 46, 1.4, 0, 0, NULL },
    { CIRCLE,  "#16171F", NULL, 0, FALSE, 78, 47.5, 4.2, 0, 0, NULL },
    { CIRCLE,  "#FFFFFF", NULL, 0, FALSE, 79.5, 46, 1.4, 0, 0, NULL },
    /* nariz y boca */
    { PATH,    "#16171F", NULL, 0, FALSE, 0, 0, 0, 0, 0,
      "M55.5 58 Q64 54.5 72.5 58 Q71.5 64.5 64 65.5 Q56.5 64.5 55.5 58 Z" },
    { PATH,    NULL, "#6F4518", 2.2, FALSE, 0, 0, 0, 0, 0,
      "M64 65.5 L64 68 M58 69 Q61.3 72.5 64 68 Q66.7 72.5 70 69" },
    /* bigotes, largos */
    { PATH,    NULL, "#F6EBDD", 1.6, FALSE, 0, 0, 0, 0, 0,
      "M47 62 L22 56 M46 66 L20 65.5 M47 70 L23 75 "
      "M81 62 L106 56 M82 66 L108 65.5 M81 70 L105 75" },
    /* el diario */
    { PATH,    "#FDFBF7", NULL, 0, FALSE, 0, 0, 0, 0, 0,
      "M27 81 L101 77 L103.5 113 L29 117.5 Z" },
    { PATH,    NULL, "#D8D2C6", 1.6, FALSE, 0, 0, 0, 0, 0, "M64 79.5 L66.2 115" },
    { PATH,    NULL, "#2B2D42", 4.6, FALSE, 0, 0, 0, 0, 0, "M34.5 88 L58.5 86.7" },
    { PATH,    NULL, "#E63946", 4.6, FALSE, 0, 0, 0, 0, 0, "M71 86 L94.5 84.7" },
    { PATH,    NULL, "#8D99AE", 2.3, FALSE, 0, 0, 0, 0, 0,
      "M35 95.5 L58.5 94.3 M35.4 101.5 L58.9 100.3 M35.8 107.5 L50 106.8" },
    { PATH,    "#FF9F1C", NULL, 0, FALSE, 0, 0, 0, 0, 0,
      "M71 92.5 L94.6 91.2 L95.3 101.6 L71.7 102.9 Z" },
    /* patitas sobre el diario */
    { ELLIPSE, "#9C6644", NULL, 0, FALSE, 34, 82.5, 8.5, 6.8, 0, NULL },
    { ELLIPSE, "#9C6644", NULL, 0, FALSE, 94, 78.5, 8.5, 6.8, 0, NULL },
    { PATH,    NULL, "#6F4518", 1.4, FALSE, 0, 0, 0, 0, 0,
      "M31 86.5 L31.6 84 M34.5 87 L34.8 84.3 M38 86.5 L37.9 84 "
      "M91 82.5 L91.6 80 M94.5 83 L94.8 80.3 M98 82.5 L97.9 80" },
    /* el río */
    { PATH,    "#457B9D", NULL, 0, TRUE, 0, 0, 0, 0, 0,
      "M0 105 Q16 98 32 105 Q48 112 64 105 Q80 98 96 105 Q112 112 128 105 L128 128 L0 128 Z" },
    { PATH,    NULL, "#A8DADC", 2.4, TRUE, 0, 0, 0, 0, 0,
      "M9 111 Q16 107.5 23 111 M83 115 Q91 111.5 99 115 M45 119 Q51 116 57 119" },
};

static void
path_from_string(cairo_t *cr, const char *d)
{
    double      cx = 0, cy = 0;
    char        cmd = 'M';
    const char *p = d;

    while (*p) {
        char  *e;
        double v[6];
        int    n, i;

        while (*p == ' ' || *p == ',')
            p++;
        if (!*p)
            break;
        if (g_ascii_isalpha(*p))
            cmd = *p++;
        n = cmd == 'M' || cmd == 'L' ? 2 : cmd == 'Q' ? 4 : cmd == 'C' ? 6 : 0;
        for (i = 0; i < n; i++) {
            while (*p == ' ' || *p == ',')
                p++;
            v[i] = g_ascii_strtod(p, &e);
            if (e == p) {
                fprintf(stderr, "camino mal escrito: %s\n", d);
                exit(1);
            }
            p = e;
        }
        switch (cmd) {
        case 'M': cairo_move_to(cr, v[0], v[1]); cmd = 'L'; break;
        case 'L': cairo_line_to(cr, v[0], v[1]); break;
        case 'Q':   /* cuadrática → cúbica */
            cairo_curve_to(cr, cx + 2.0 / 3 * (v[0] - cx), cy + 2.0 / 3 * (v[1] - cy),
                           v[2] + 2.0 / 3 * (v[0] - v[2]), v[3] + 2.0 / 3 * (v[1] - v[3]),
                           v[2], v[3]);
            break;
        case 'C': cairo_curve_to(cr, v[0], v[1], v[2], v[3], v[4], v[5]); break;
        case 'Z': case 'z': cairo_close_path(cr); break;
        default:
            fprintf(stderr, "comando de camino no soportado: %c\n", cmd);
            exit(1);
        }
        cairo_get_current_point(cr, &cx, &cy);
    }
}

static void
rrect(cairo_t *cr, double x, double y, double w, double h, double r)
{
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

static void
shape_path(cairo_t *cr, const Shape *s)
{
    cairo_new_path(cr);
    switch (s->kind) {
    case RRECT:   rrect(cr, s->a, s->b, s->c, s->d, s->e); break;
    case CIRCLE:  cairo_arc(cr, s->a, s->b, s->c, 0, 2 * M_PI); break;
    case ELLIPSE:
        cairo_save(cr);
        cairo_translate(cr, s->a, s->b);
        cairo_scale(cr, s->c, s->d);
        cairo_arc(cr, 0, 0, 1, 0, 2 * M_PI);
        cairo_restore(cr);
        break;
    case PATH:    path_from_string(cr, s->d_path); break;
    }
}

static void
vector_png(int size, const char *path)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t         *cr = cairo_create(s);
    guint            i;

    cairo_scale(cr, size / 128.0, size / 128.0);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    for (i = 0; i < G_N_ELEMENTS(otter); i++) {
        const Shape *sh = &otter[i];
        cairo_save(cr);
        if (sh->clip) {
            rrect(cr, otter[0].a, otter[0].b, otter[0].c, otter[0].d, otter[0].e);
            cairo_clip(cr);
        }
        shape_path(cr, sh);
        if (sh->fill) {
            set_hex(cr, sh->fill, 1);
            cairo_fill_preserve(cr);
        }
        if (sh->stroke) {
            set_hex(cr, sh->stroke, 1);
            cairo_set_line_width(cr, sh->width);
            cairo_stroke(cr);
        }
        cairo_restore(cr);
    }
    cairo_destroy(cr);
    if (cairo_surface_write_to_png(s, path) != CAIRO_STATUS_SUCCESS) {
        fprintf(stderr, "no se pudo escribir %s\n", path);
        exit(1);
    }
    cairo_surface_destroy(s);
}

static char *
num(double v)
{
    char buf[G_ASCII_DTOSTR_BUF_SIZE];
    return g_strdup(g_ascii_formatd(buf, sizeof buf, "%g", v));   /* siempre con punto */
}

static void
vector_svg(const char *path)
{
    FILE *f = fopen(path, "w");
    guint i;
    if (!f) {
        perror(path);
        exit(1);
    }
    fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
               "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"128\" height=\"128\" "
               "viewBox=\"0 0 128 128\">\n"
               "<!-- OtterNews: una nutria que flota en el río leyendo el diario.\n"
               "     Logo original (Sculptor Astro Soft), CC BY-SA 4.0.\n"
               "     Generado por tools/make-icons.c: editar ahí. -->\n"
               "<defs><clipPath id=\"fondo\"><rect x=\"4\" y=\"4\" width=\"120\" "
               "height=\"120\" rx=\"30\"/></clipPath></defs>\n");
    for (i = 0; i < G_N_ELEMENTS(otter); i++) {
        const Shape *s = &otter[i];
        char *a = num(s->a), *b = num(s->b), *c = num(s->c), *d = num(s->d), *e = num(s->e);
        char *w = num(s->width);
        GString *attr = g_string_new(NULL);

        g_string_append_printf(attr, " fill=\"%s\"", s->fill ? s->fill : "none");
        if (s->stroke)
            g_string_append_printf(attr, " stroke=\"%s\" stroke-width=\"%s\" "
                                         "stroke-linecap=\"round\" stroke-linejoin=\"round\"",
                                   s->stroke, w);
        if (s->clip)
            g_string_append(attr, " clip-path=\"url(#fondo)\"");
        switch (s->kind) {
        case RRECT:
            fprintf(f, "<rect x=\"%s\" y=\"%s\" width=\"%s\" height=\"%s\" rx=\"%s\"%s/>\n",
                    a, b, c, d, e, attr->str);
            break;
        case CIRCLE:
            fprintf(f, "<circle cx=\"%s\" cy=\"%s\" r=\"%s\"%s/>\n", a, b, c, attr->str);
            break;
        case ELLIPSE:
            fprintf(f, "<ellipse cx=\"%s\" cy=\"%s\" rx=\"%s\" ry=\"%s\"%s/>\n",
                    a, b, c, d, attr->str);
            break;
        case PATH:
            fprintf(f, "<path d=\"%s\"%s/>\n", s->d_path, attr->str);
            break;
        }
        g_string_free(attr, TRUE);
        g_free(a); g_free(b); g_free(c); g_free(d); g_free(e); g_free(w);
    }
    fprintf(f, "</svg>\n");
    fclose(f);
}

/* ====================================================================
 * Todo junto
 * ==================================================================== */

static char *
app_png(const char *base, int size)
{
    char *dir = g_strdup_printf("%s/hicolor/%dx%d/apps", base, size, size);
    char *p = g_build_filename(dir, "otternews.png", NULL);
    g_mkdir_with_parents(dir, 0755);
    g_free(dir);
    return p;
}

int
main(int argc, char **argv)
{
    const char *base = argc > 1 ? argv[1] : "data/icons";
    static const int big[] = { 22, 24, 32, 48, 64, 128, 256 };
    char *p, *dir;
    guint i;

    check_grid(px16, 16);
    check_grid(px24, 24);

    p = app_png(base, 16);
    pixel_png(px16, 16, 1, p);
    g_free(p);
    for (i = 0; i < G_N_ELEMENTS(big); i++) {
        p = app_png(base, big[i]);
        pixel_png_framed(px24, 24, big[i], p);
        g_free(p);
    }

    /* el escalable es el mismo pixel art de 24 (como LynxView y RhinoChat) */
    dir = g_strdup_printf("%s/hicolor/scalable/apps", base);
    g_mkdir_with_parents(dir, 0755);
    p = g_build_filename(dir, "otternews.svg", NULL);
    pixel_svg(px24, 24, p);
    g_free(p);
    g_free(dir);

    dir = g_strdup_printf("%s/pixelart", base);
    g_mkdir_with_parents(dir, 0755);
    p = g_build_filename(dir, "otternews-16.svg", NULL);
    pixel_svg(px16, 16, p);
    g_free(p);
    g_free(dir);

    /* versión vectorial (no se instala): para afiches, la web, etc. */
    dir = g_strdup_printf("%s/vectorial", base);
    g_mkdir_with_parents(dir, 0755);
    p = g_build_filename(dir, "otternews.svg", NULL);
    vector_svg(p);
    g_free(p);
    p = g_build_filename(dir, "otternews-512.png", NULL);
    vector_png(512, p);
    g_free(p);
    g_free(dir);

    printf("Íconos escritos en %s/\n", base);
    return 0;
}
