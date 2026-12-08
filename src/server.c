/* server.c - servidores de noticias: modelo y almacenamiento
 *
 * La configuración (servers.conf) se puede copiar o respaldar sin llevarse
 * las contraseñas, que van en «passwords», con permisos 0600 (solo las
 * puede leer tu usuario).
 *
 * Copyright (C) 2026 Sculptor Astro Soft
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <unistd.h>
#include <glib/gstdio.h>
#include "server.h"

static GPtrArray *servers;

Server *
server_new(void)
{
    Server *s = g_new0(Server, 1);
    s->security = SEC_TLS;
    s->port = 563;
    s->remember_password = TRUE;
    return s;
}

Server *
server_copy(const Server *s)
{
    Server *c = g_new0(Server, 1);
    *c = *s;
    c->id = g_strdup(s->id);
    c->name = g_strdup(s->name);
    c->host = g_strdup(s->host);
    c->user = g_strdup(s->user);
    c->password = g_strdup(s->password);
    c->tls_fpr = g_strdup(s->tls_fpr);
    c->fullname = g_strdup(s->fullname);
    c->email = g_strdup(s->email);
    c->organization = g_strdup(s->organization);
    c->signature = g_strdup(s->signature);
    return c;
}

void
server_free(Server *s)
{
    if (!s)
        return;
    if (s->password) {
        memset(s->password, 0, strlen(s->password));   /* no dejarla en memoria */
        g_free(s->password);
    }
    g_free(s->id); g_free(s->name); g_free(s->host); g_free(s->user);
    g_free(s->tls_fpr); g_free(s->fullname); g_free(s->email);
    g_free(s->organization); g_free(s->signature);
    g_free(s);
}

const char *
server_label(const Server *s)
{
    return s->name && *s->name ? s->name : (s->host ? s->host : "");
}

int
server_default_port(ServerSecurity sec)
{
    return sec == SEC_TLS ? 563 : 119;
}

const char *
server_security_name(ServerSecurity sec)
{
    return sec == SEC_TLS ? "TLS" : sec == SEC_STARTTLS ? "STARTTLS" : "sin cifrar";
}

GPtrArray *
servers_get(void)
{
    if (!servers)
        servers = g_ptr_array_new_with_free_func((GDestroyNotify) server_free);
    return servers;
}

Server *
servers_find(const char *id)
{
    GPtrArray *a = servers_get();
    guint      i;
    for (i = 0; id && i < a->len; i++)
        if (!strcmp(((Server *) a->pdata[i])->id, id))
            return a->pdata[i];
    return NULL;
}

char *
servers_new_id(void)
{
    int n = 1;
    for (;;) {
        char *id = g_strdup_printf("servidor-%d", n++);
        if (!servers_find(id))
            return id;
        g_free(id);
    }
}

void
servers_add(Server *s)
{
    if (!s->id)
        s->id = servers_new_id();
    g_ptr_array_add(servers_get(), s);
}

void
servers_remove(Server *s)
{
    g_ptr_array_remove(servers_get(), s);   /* lo libera */
}

char *
otter_config_dir(void)
{
    return g_build_filename(g_get_user_config_dir(), "otternews", NULL);
}

char *
otter_data_dir(void)
{
    return g_build_filename(g_get_user_data_dir(), "otternews", NULL);
}

static char *
conf_file(const char *name)
{
    char *d = otter_config_dir(), *p = g_build_filename(d, name, NULL);
    g_free(d);
    return p;
}

static char *
kf_str(GKeyFile *kf, const char *g, const char *k)
{
    char *v = g_key_file_get_string(kf, g, k, NULL);
    return v ? v : g_strdup("");
}

static int
kf_int(GKeyFile *kf, const char *g, const char *k, int def)
{
    GError *e = NULL;
    int     v = g_key_file_get_integer(kf, g, k, &e);
    if (e) { g_error_free(e); return def; }
    return v;
}

static gboolean
kf_bool(GKeyFile *kf, const char *g, const char *k, gboolean def)
{
    GError  *e = NULL;
    gboolean v = g_key_file_get_boolean(kf, g, k, &e);
    if (e) { g_error_free(e); return def; }
    return v;
}

static ServerSecurity
sec_from(const char *s)
{
    if (!g_strcmp0(s, "starttls")) return SEC_STARTTLS;
    if (!g_strcmp0(s, "ninguna")) return SEC_NONE;
    return SEC_TLS;
}

static const char *
sec_to(ServerSecurity s)
{
    return s == SEC_STARTTLS ? "starttls" : s == SEC_NONE ? "ninguna" : "tls";
}

void
servers_load(void)
{
    GPtrArray *arr = servers_get();
    GKeyFile  *kf = g_key_file_new(), *pw = g_key_file_new();
    char      *path = conf_file("servers.conf"), *ppath = conf_file("passwords");
    char     **groups;
    int        i;

    g_ptr_array_set_size(arr, 0);
    if (!g_key_file_load_from_file(kf, path, G_KEY_FILE_KEEP_COMMENTS, NULL))
        goto out;
    g_key_file_load_from_file(pw, ppath, G_KEY_FILE_NONE, NULL);
    groups = g_key_file_get_groups(kf, NULL);
    for (i = 0; groups[i]; i++) {
        const char *g = groups[i];
        Server     *s;
        char       *t;
        if (!g_str_has_prefix(g, "servidor-"))
            continue;
        s = g_new0(Server, 1);
        s->id = g_strdup(g);
        s->name = kf_str(kf, g, "nombre");
        s->host = kf_str(kf, g, "servidor");
        t = kf_str(kf, g, "seguridad");
        s->security = sec_from(t);
        g_free(t);
        s->port = kf_int(kf, g, "puerto", server_default_port(s->security));
        s->user = kf_str(kf, g, "usuario");
        s->remember_password = kf_bool(kf, g, "recordar_contrasena", TRUE);
        s->tls_fpr = g_key_file_get_string(kf, g, "certificado_aceptado", NULL);
        s->fullname = kf_str(kf, g, "nombre_remitente");
        s->email = kf_str(kf, g, "correo");
        s->organization = kf_str(kf, g, "organizacion");
        s->signature = kf_str(kf, g, "firma");
        if (s->remember_password)
            s->password = g_key_file_get_string(pw, g, "contrasena", NULL);
        g_ptr_array_add(arr, s);
    }
    g_strfreev(groups);
out:
    g_key_file_free(kf);
    g_key_file_free(pw);
    g_free(path);
    g_free(ppath);
}

/* Escritura atómica con los permisos dados (g_file_set_contents usa 0666&~umask) */
static gboolean
write_private(const char *path, const char *data, GError **err)
{
    char    *tmp = g_strconcat(path, ".nuevo", NULL);
    gsize    len = strlen(data);
    gboolean ok = FALSE;
    int      fd = g_open(tmp, O_WRONLY | O_CREAT | O_TRUNC, 0600);

    if (fd < 0) {
        g_set_error(err, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "No se pudo escribir %s: %s", tmp, g_strerror(errno));
        goto out;
    }
    g_chmod(tmp, 0600);   /* por si ya existía con otros permisos */
    if (write(fd, data, len) != (gssize) len || fsync(fd) != 0) {
        g_set_error(err, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "Error al escribir %s: %s", tmp, g_strerror(errno));
        close(fd);
        g_unlink(tmp);
        goto out;
    }
    close(fd);
    if (g_rename(tmp, path) != 0) {
        g_set_error(err, G_FILE_ERROR, g_file_error_from_errno(errno),
                    "No se pudo reemplazar %s: %s", path, g_strerror(errno));
        g_unlink(tmp);
        goto out;
    }
    ok = TRUE;
out:
    g_free(tmp);
    return ok;
}

gboolean
servers_save(GError **err)
{
    GPtrArray *arr = servers_get();
    GKeyFile  *kf = g_key_file_new(), *pw = g_key_file_new();
    char      *dir = otter_config_dir();
    char      *path = conf_file("servers.conf"), *ppath = conf_file("passwords");
    char      *data;
    gboolean   ok;
    guint      i;

    g_mkdir_with_parents(dir, 0700);
    g_key_file_set_comment(kf, NULL, NULL,
        " Servidores de OtterNews. Las contraseñas NO están acá:\n"
        " se guardan aparte en el archivo «passwords» (permisos 0600).", NULL);
    g_key_file_set_comment(pw, NULL, NULL,
        " Contraseñas de OtterNews, en texto plano: este archivo solo\n"
        " debe poder leerlo tu usuario (permisos 0600). No lo compartas.", NULL);

    for (i = 0; i < arr->len; i++) {
        Server     *s = arr->pdata[i];
        const char *g = s->id;
        g_key_file_set_string(kf, g, "nombre", s->name ? s->name : "");
        g_key_file_set_string(kf, g, "servidor", s->host ? s->host : "");
        g_key_file_set_integer(kf, g, "puerto", s->port);
        g_key_file_set_string(kf, g, "seguridad", sec_to(s->security));
        g_key_file_set_string(kf, g, "usuario", s->user ? s->user : "");
        g_key_file_set_boolean(kf, g, "recordar_contrasena", s->remember_password);
        if (s->tls_fpr && *s->tls_fpr)
            g_key_file_set_string(kf, g, "certificado_aceptado", s->tls_fpr);
        g_key_file_set_string(kf, g, "nombre_remitente", s->fullname ? s->fullname : "");
        g_key_file_set_string(kf, g, "correo", s->email ? s->email : "");
        g_key_file_set_string(kf, g, "organizacion", s->organization ? s->organization : "");
        g_key_file_set_string(kf, g, "firma", s->signature ? s->signature : "");
        if (s->remember_password && s->password && *s->password)
            g_key_file_set_string(pw, g, "contrasena", s->password);
    }

    data = g_key_file_to_data(kf, NULL, NULL);
    ok = write_private(path, data, err);
    g_free(data);
    if (ok) {
        data = g_key_file_to_data(pw, NULL, NULL);
        ok = write_private(ppath, data, err);
        memset(data, 0, strlen(data));
        g_free(data);
    }
    g_key_file_free(kf);
    g_key_file_free(pw);
    g_free(dir);
    g_free(path);
    g_free(ppath);
    return ok;
}
