/* server.h - servidores de noticias: modelo y almacenamiento
 *
 * La configuración va en ~/.config/otternews/servers.conf y las
 * contraseñas aparte, en ~/.config/otternews/passwords (permisos 0600).
 *
 * Copyright (C) 2026 Sculptor Astro Soft
 * Licencia: GNU GPL v3 o posterior. Ver COPYING.
 */
#ifndef OTTERNEWS_SERVER_H
#define OTTERNEWS_SERVER_H

#include <glib.h>

typedef enum { SEC_TLS = 0, SEC_STARTTLS, SEC_NONE } ServerSecurity;

typedef struct {
    char           *id;            /* "servidor-1": clave interna estable */
    char           *name;          /* nombre visible */
    char           *host;
    int             port;
    ServerSecurity  security;
    char           *user;          /* vacío: sin AUTHINFO */
    char           *password;      /* en memoria; se guarda aparte */
    gboolean        remember_password;
    char           *tls_fpr;       /* certificado aceptado a mano (SHA-256) */

    /* identidad para publicar */
    char           *fullname;
    char           *email;
    char           *organization;
    char           *signature;
} Server;

Server     *server_new(void);
Server     *server_copy(const Server *s);
void        server_free(Server *s);
const char *server_label(const Server *s);     /* nombre, o el host */
int         server_default_port(ServerSecurity sec);
const char *server_security_name(ServerSecurity sec);

/* Lista global (Server*) */
GPtrArray  *servers_get(void);
Server     *servers_find(const char *id);
void        servers_load(void);
gboolean    servers_save(GError **err);
void        servers_add(Server *s);            /* toma posesión */
void        servers_remove(Server *s);
char       *servers_new_id(void);

char       *otter_config_dir(void);            /* ~/.config/otternews */
char       *otter_data_dir(void);              /* ~/.local/share/otternews */

#endif
