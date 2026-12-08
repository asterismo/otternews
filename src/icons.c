/* icons.c - íconos propios para lo que GTK2 no trae de stock (nuevo tema,
 * responder, grupos…). Se dibujan con cairo en cada tamaño que pide el
 * tema, así salen nítidos en el menú (16 px) y en la barra (24 px).
 *
 * Copyright (C) 2026 Santiago Roland Alvarez (@asterismo)
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <math.h>
#include <gtk/gtk.h>
#include "icons.h"
#include "i18n.h"

typedef void (*DrawFn)(cairo_t *cr);

#define INK    0x3A3D52   /* un poco más claro que el fondo de la familia */
#define ORANGE 0xFF9F1C
#define RIVER  0x457B9D
#define PAPER  0xF4F1EA

static void
rgb(cairo_t *cr, guint32 c)
{
    cairo_set_source_rgb(cr, ((c >> 16) & 255) / 255.0, ((c >> 8) & 255) / 255.0,
                         (c & 255) / 255.0);
}

/* Globo de diálogo: rectángulo redondeado con la colita abajo */
static void
bubble(cairo_t *cr, double x, double y, double w, double h, double r, gboolean tail_left)
{
    double tx = tail_left ? x + w * 0.25 : x + w * 0.75;
    cairo_new_sub_path(cr);
    cairo_arc(cr, x + w - r, y + r, r, -M_PI / 2, 0);
    cairo_arc(cr, x + w - r, y + h - r, r, 0, M_PI / 2);
    cairo_line_to(cr, tx + 2.5, y + h);
    cairo_line_to(cr, tail_left ? tx - 2.5 : tx + 3.5, y + h + 4);
    cairo_line_to(cr, tx - 2.5, y + h);
    cairo_arc(cr, x + r, y + h - r, r, M_PI / 2, M_PI);
    cairo_arc(cr, x + r, y + r, r, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
}

static void
text_lines(cairo_t *cr, double x, double y, double w, int n)
{
    int i;
    cairo_set_line_width(cr, 1.6);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    for (i = 0; i < n; i++) {
        cairo_move_to(cr, x, y + i * 3.4);
        cairo_line_to(cr, x + (i == n - 1 ? w * 0.6 : w), y + i * 3.4);
    }
    cairo_stroke(cr);
}

static void
draw_new_topic(cairo_t *cr)
{
    rgb(cr, INK);
    bubble(cr, 1.5, 3, 17, 13, 3.5, TRUE);
    cairo_fill(cr);
    rgb(cr, PAPER);
    text_lines(cr, 5, 7.3, 9.5, 2);
    /* + naranja */
    rgb(cr, ORANGE);
    cairo_arc(cr, 18, 17, 5.6, 0, 2 * M_PI);
    cairo_fill(cr);
    rgb(cr, 0xFFFFFF);
    cairo_set_line_width(cr, 2.2);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, 18, 14);
    cairo_line_to(cr, 18, 20);
    cairo_move_to(cr, 15, 17);
    cairo_line_to(cr, 21, 17);
    cairo_stroke(cr);
}

static void
draw_reply(cairo_t *cr)
{
    rgb(cr, INK);
    bubble(cr, 5, 2, 17, 13, 3.5, FALSE);
    cairo_fill(cr);
    rgb(cr, PAPER);
    text_lines(cr, 9, 6.3, 9.5, 2);
    /* flecha curva hacia la izquierda */
    rgb(cr, ORANGE);
    cairo_set_line_width(cr, 2.6);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_move_to(cr, 13, 21.5);
    cairo_curve_to(cr, 13, 15.5, 9, 14, 5, 14);
    cairo_stroke(cr);
    cairo_move_to(cr, 1.2, 14);
    cairo_line_to(cr, 6.2, 10);
    cairo_line_to(cr, 6.2, 18);
    cairo_close_path(cr);
    cairo_fill(cr);
}

static void
draw_groups(cairo_t *cr)
{
    int i;
    for (i = 0; i < 3; i++) {
        double y = 3 + i * 6.5;
        /* casilla: las dos primeras marcadas */
        rgb(cr, INK);
        cairo_rectangle(cr, 2, y, 5, 5);
        cairo_fill(cr);
        if (i < 2) {
            rgb(cr, ORANGE);
            cairo_set_line_width(cr, 1.8);
            cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
            cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
            cairo_move_to(cr, 3, y + 2.4);
            cairo_line_to(cr, 4.3, y + 3.8);
            cairo_line_to(cr, 7.8, y - 0.6);
            cairo_stroke(cr);
        }
        rgb(cr, i < 2 ? INK : RIVER);
        cairo_set_line_width(cr, 2.2);
        cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
        cairo_move_to(cr, 10, y + 2.5);
        cairo_line_to(cr, i == 1 ? 18 : 21.5, y + 2.5);
        cairo_stroke(cr);
    }
}

static void
draw_group(cairo_t *cr)
{
    rgb(cr, RIVER);
    bubble(cr, 1.5, 2, 14, 10, 3, TRUE);
    cairo_fill(cr);
    rgb(cr, INK);
    bubble(cr, 8.5, 8.5, 14, 10, 3, FALSE);
    cairo_fill(cr);
    rgb(cr, PAPER);
    text_lines(cr, 12, 12, 7, 2);
}

static void
draw_mark_read(cairo_t *cr)
{
    rgb(cr, INK);
    bubble(cr, 1.5, 3, 17, 13, 3.5, TRUE);
    cairo_fill(cr);
    rgb(cr, PAPER);
    text_lines(cr, 5, 7.3, 9.5, 2);
    rgb(cr, RIVER);
    cairo_arc(cr, 18, 17, 5.6, 0, 2 * M_PI);
    cairo_fill(cr);
    rgb(cr, 0xFFFFFF);
    cairo_set_line_width(cr, 2.1);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);
    cairo_move_to(cr, 15.3, 17.2);
    cairo_line_to(cr, 17.3, 19.2);
    cairo_line_to(cr, 20.8, 14.8);
    cairo_stroke(cr);
}

static void
draw_server(cairo_t *cr)
{
    int i;
    for (i = 0; i < 2; i++) {
        double y = 3 + i * 9;
        rgb(cr, INK);
        cairo_new_sub_path(cr);
        cairo_arc(cr, 19, y + 2, 2, -M_PI / 2, 0);
        cairo_arc(cr, 19, y + 6, 2, 0, M_PI / 2);
        cairo_arc(cr, 5, y + 6, 2, M_PI / 2, M_PI);
        cairo_arc(cr, 5, y + 2, 2, M_PI, 3 * M_PI / 2);
        cairo_close_path(cr);
        cairo_fill(cr);
        rgb(cr, i ? ORANGE : 0x8BD17C);
        cairo_arc(cr, 6.5, y + 4, 1.3, 0, 2 * M_PI);
        cairo_fill(cr);
        rgb(cr, PAPER);
        cairo_set_line_width(cr, 1.2);
        cairo_move_to(cr, 11, y + 4);
        cairo_line_to(cr, 18.5, y + 4);
        cairo_stroke(cr);
    }
    rgb(cr, RIVER);
    cairo_set_line_width(cr, 1.6);
    cairo_move_to(cr, 12, 20);
    cairo_line_to(cr, 12, 22.5);
    cairo_move_to(cr, 6, 22.5);
    cairo_line_to(cr, 18, 22.5);
    cairo_stroke(cr);
}

/* el de siempre de los canales: punto y dos ondas sobre un cuadrado naranja */
static void
draw_feed(cairo_t *cr)
{
    rgb(cr, ORANGE);
    cairo_new_sub_path(cr);
    cairo_arc(cr, 18, 6, 3, -M_PI / 2, 0);
    cairo_arc(cr, 18, 18, 3, 0, M_PI / 2);
    cairo_arc(cr, 6, 18, 3, M_PI / 2, M_PI);
    cairo_arc(cr, 6, 6, 3, M_PI, 3 * M_PI / 2);
    cairo_close_path(cr);
    cairo_fill(cr);
    rgb(cr, 0xFFFFFF);
    cairo_arc(cr, 7.5, 16.5, 1.9, 0, 2 * M_PI);
    cairo_fill(cr);
    cairo_set_line_width(cr, 2.2);
    cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
    cairo_arc(cr, 6, 18, 6.5, -M_PI / 2, 0);
    cairo_stroke(cr);
    cairo_arc(cr, 6, 18, 11, -M_PI / 2, 0);
    cairo_stroke(cr);
}

static GdkPixbuf *
render(DrawFn fn, int size)
{
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
    cairo_t         *cr = cairo_create(s);
    GdkPixbuf       *pb;
    guchar          *src, *dst;
    int              ss, ds, x, y;

    cairo_scale(cr, size / 24.0, size / 24.0);
    fn(cr);
    cairo_destroy(cr);
    cairo_surface_flush(s);

    /* ARGB premultiplicado (cairo) → RGBA (gdk-pixbuf) */
    pb = gdk_pixbuf_new(GDK_COLORSPACE_RGB, TRUE, 8, size, size);
    src = cairo_image_surface_get_data(s);
    ss = cairo_image_surface_get_stride(s);
    dst = gdk_pixbuf_get_pixels(pb);
    ds = gdk_pixbuf_get_rowstride(pb);
    for (y = 0; y < size; y++) {
        guint32 *in = (guint32 *) (src + (gsize) y * ss);
        guchar  *out = dst + (gsize) y * ds;
        for (x = 0; x < size; x++, out += 4) {
            guint32 p = in[x];
            guint   a = p >> 24;
            if (a == 0) {
                out[0] = out[1] = out[2] = out[3] = 0;
                continue;
            }
            out[0] = (((p >> 16) & 255) * 255 + a / 2) / a;
            out[1] = (((p >> 8) & 255) * 255 + a / 2) / a;
            out[2] = ((p & 255) * 255 + a / 2) / a;
            out[3] = a;
        }
    }
    cairo_surface_destroy(s);
    return pb;
}

void
icons_register(void)
{
    static const struct { const char *id; DrawFn fn; } icons[] = {
        { OTTER_STOCK_NEW_TOPIC, draw_new_topic },
        { OTTER_STOCK_REPLY,     draw_reply },
        { OTTER_STOCK_GROUPS,    draw_groups },
        { OTTER_STOCK_GROUP,     draw_group },
        { OTTER_STOCK_MARK_READ, draw_mark_read },
        { OTTER_STOCK_SERVER,    draw_server },
        { OTTER_STOCK_FEED,      draw_feed },
    };
    static const GtkIconSize sizes[] = {
        GTK_ICON_SIZE_MENU, GTK_ICON_SIZE_SMALL_TOOLBAR, GTK_ICON_SIZE_LARGE_TOOLBAR,
        GTK_ICON_SIZE_BUTTON, GTK_ICON_SIZE_DND, GTK_ICON_SIZE_DIALOG
    };
    GtkIconFactory *fac = gtk_icon_factory_new();
    guint           i, j;

    for (i = 0; i < G_N_ELEMENTS(icons); i++) {
        GtkIconSet    *set = gtk_icon_set_new();
        GtkIconSource *src;
        GdkPixbuf     *pb;
        int            w, h;

        for (j = 0; j < G_N_ELEMENTS(sizes); j++) {
            if (!gtk_icon_size_lookup(sizes[j], &w, &h))
                continue;
            pb = render(icons[i].fn, MIN(w, h));
            src = gtk_icon_source_new();
            gtk_icon_source_set_pixbuf(src, pb);
            gtk_icon_source_set_size(src, sizes[j]);
            gtk_icon_source_set_size_wildcarded(src, FALSE);
            gtk_icon_set_add_source(set, src);
            gtk_icon_source_free(src);
            g_object_unref(pb);
        }
        pb = render(icons[i].fn, 48);     /* comodín para cualquier otro tamaño */
        src = gtk_icon_source_new();
        gtk_icon_source_set_pixbuf(src, pb);
        gtk_icon_set_add_source(set, src);
        gtk_icon_source_free(src);
        g_object_unref(pb);

        gtk_icon_factory_add(fac, icons[i].id, set);
        gtk_icon_set_unref(set);
    }
    gtk_icon_factory_add_default(fac);
    g_object_unref(fac);
}
