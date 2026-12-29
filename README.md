<p align="center"><img src="data/icons/hicolor/128x128/apps/otternews-logo.png" alt="OtterNews" width="128"></p>

# OtterNews

*La nutria flota en el río y lee las noticias.*

Lector de grupos de noticias (Usenet/NNTP) y de **canales RSS y Atom**,
escrito en C con GTK+ 2, pensado para los servidores chicos y amables del
tildeverso. **Solo texto**: nada de binarios, NZB ni descargas grandes, solo
conversaciones. Los grupos se leen **como un foro**: cada tema con su
asunto, quién lo empezó, cuántas respuestas tiene y cuándo se movió por
última vez. Los canales, en el mismo lugar y de la misma manera.

Licencia: GNU GPL v3 o posterior (ver `COPYING`). Copyright © 2026 Santiago Roland Alvarez (@asterismo).

Es la versión de escritorio de
[OtterNews para Android](https://github.com/asterismo/otternews-android).

## La familia

Ocho programas chicos y rápidos en C con GTK+ 2, con el mismo aspecto, el
mismo instalador y las mismas traducciones. Andan bien en máquinas viejas y
en Slackware 15.0 de 32 bits. Los logos son del mismo juego, en estilo
GNUstep / WindowMaker: cada animal, de perfil, con su objeto. En la barra
de tareas y en el dock, el ícono muestra lo que hace cada programa, con su
forma y su color para reconocerlo de un vistazo, y el animalito chico. La barra de herramientas
(RhinoChat no tiene, como Pidgin) se ve igual en todos: normal, con los íconos y el nombre abajo, o compacta,
solo con íconos chicos (*Ver → Barra de herramientas compacta*, *Ctrl+Alt+H*).

| Logo | Ícono | Programa | Para qué |
|---|---|---|---|
| <img src="https://raw.githubusercontent.com/asterismo/lynxview/main/data/icons/hicolor/48x48/apps/lynxview-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/lynxview/main/data/icons/hicolor/32x32/apps/lynxview.png" width="32" alt=""> | [**LynxView**](https://github.com/asterismo/lynxview) | visor de imágenes al estilo IrfanView |
| <img src="https://raw.githubusercontent.com/asterismo/rhinochat/main/data/icons/rhinochat-logo-48.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/rhinochat/main/data/icons/rhinochat-32.png" width="32" alt=""> | [**RhinoChat**](https://github.com/asterismo/rhinochat) | mensajería XMPP (Jabber) al estilo Pidgin |
| <img src="https://raw.githubusercontent.com/asterismo/pelicanmail/main/data/icons/hicolor/48x48/apps/pelicanmail-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/pelicanmail/main/data/icons/hicolor/32x32/apps/pelicanmail.png" width="32" alt=""> | [**PelicanMail**](https://github.com/asterismo/pelicanmail) | correo al estilo Sylpheed, con OpenPGP |
| <img src="https://raw.githubusercontent.com/asterismo/otternews/main/data/icons/hicolor/48x48/apps/otternews-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/otternews/main/data/icons/hicolor/32x32/apps/otternews.png" width="32" alt=""> | [**OtterNews**](https://github.com/asterismo/otternews) | grupos de noticias (Usenet/NNTP) leídos como un foro |
| <img src="https://raw.githubusercontent.com/asterismo/crowfiler/main/data/icons/hicolor/48x48/apps/crowfiler-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/crowfiler/main/data/icons/hicolor/32x32/apps/crowfiler.png" width="32" alt=""> | [**CrowFiler**](https://github.com/asterismo/crowfiler) | archivos, a medio camino entre ROX-Filer y PCManFM |
| <img src="https://raw.githubusercontent.com/asterismo/owledit/main/data/icons/hicolor/48x48/apps/owledit-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/owledit/main/data/icons/hicolor/32x32/apps/owledit.png" width="32" alt=""> | [**OwlEdit**](https://github.com/asterismo/owledit) | editor de texto al estilo Geany, con edición en varias columnas |
| <img src="https://raw.githubusercontent.com/asterismo/dogreader/main/data/icons/hicolor/48x48/apps/dogreader-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/dogreader/main/data/icons/hicolor/32x32/apps/dogreader.png" width="32" alt=""> | [**DogReader**](https://github.com/asterismo/dogreader) | lector de PDF liviano, para leer y corregir con comentarios |
| <img src="https://raw.githubusercontent.com/asterismo/batradio/main/data/icons/hicolor/48x48/apps/batradio-logo.png" width="32" alt=""> | <img src="https://raw.githubusercontent.com/asterismo/batradio/main/data/icons/hicolor/32x32/apps/batradio.png" width="32" alt=""> | [**BatRadio**](https://github.com/asterismo/batradio) | radio por internet, al estilo Goodvibes |

Todos se compilan con `make`, se instalan con `make install` y traen
SlackBuild; los que ya tienen `./install.sh` y `./uninstall.sh` los usan
igual.

<p align="center"><img src="data/screenshots/otternews.png" alt="OtterNews con un tema abierto como conversación" width="720"></p>

## Qué hace (versión 0.3.0)

**Tres paneles**, como PelicanMail: servidores y grupos | temas | el tema
abierto. Los divisores, el tamaño de la ventana, la vista elegida y el
último grupo abierto se recuerdan.

**Servidores**
- Varios servidores, cada uno con su **identidad** para publicar (nombre,
  correo, organización y firma).
- **Servidores conocidos ya cargados**: al agregar uno se puede elegir de
  la lista en vez de escribir los datos.

  | Servidor | Dirección | Cuenta |
  |---|---|---|
  | tilde.club | `news.tilde.club`, SSL/TLS 563 | Se lee sin cuenta; para publicar desde afuera, la de tilde.club |
  | tilde.green | `news.tilde.green`, SSL/TLS 563 | La de tilde.green (sin ella se ven pocos grupos) |
  | Eternal September | `news.eternal-september.org`, SSL/TLS 563 | Registro gratis en eternal-september.org |

  La primera vez que se abre OtterNews ofrece **leer tilde.club ya**, sin
  cuenta: los grupos `tilde.*` se comparten entre los servidores del
  tildeverso.
- **SSL/TLS** directo (puerto 563, el recomendado), **STARTTLS** o sin
  cifrar (puerto 119), y **AUTHINFO USER/PASS**. Con TLS se manda el nombre
  del servidor (SNI, RFC 8143). Si el servidor pide iniciar sesión a mitad
  de camino (respuesta 480), OtterNews lo hace solo.
- Botón **Probar conexión**: conecta, inicia sesión y muestra si se puede
  publicar y qué capacidades tiene el servidor.
- Certificados verificados con las autoridades del sistema. Si uno no es
  confiable (lo habitual en un tilde con certificado autofirmado) se muestra
  su huella SHA-256 y se puede aceptar ese certificado puntual; si cambia,
  vuelve a preguntar.
- Si con SSL/TLS el puerto resulta hablar texto plano, se pasa a STARTTLS
  (nunca a una conexión sin cifrar) y se corrige la configuración; y si
  con STARTTLS el puerto espera TLS directo, se usa TLS directo.
- Si falta la contraseña o el servidor la rechaza, se pide de nuevo.

**Grupos**
- Lista de grupos del servidor con sus **descripciones**, cantidad de
  artículos y estado (moderado, solo lectura). **Búsqueda** por nombre y
  descripción (sin importar mayúsculas ni tildes) y casillas para
  **suscribirse**.
- A la izquierda, los grupos suscriptos con el **número de no leídos**.

**Temas tipo foro**
- Se bajan solo los **encabezados** (OVER, o XOVER en servidores viejos); el
  cuerpo de cada mensaje, recién al abrir el tema. La primera vez que se
  abre un grupo se bajan los últimos 300 artículos (se cambia en
  *Preferencias*); después, solo lo nuevo.
- Los temas se arman con el **algoritmo de Jamie Zawinski**: por
  References, y por asunto para las respuestas que perdieron las
  referencias. Aguanta referencias rotas o en bucle.
- Cada tema en dos líneas: el **asunto** y debajo quién lo empezó, cuántas
  respuestas tiene y la **última actividad**. Los que tienen mensajes nuevos
  van en **negrita**, con la cantidad a la derecha.
- **Filtrar los temas** del grupo (`Ctrl+K`) por asunto, por autor o en el
  texto (en los mensajes ya bajados), y opción de ver solo los temas con
  mensajes nuevos. Lo que se filtra también se resalta en el tema abierto.

**Buscar**
- **Dentro del tema abierto, como en un navegador** (`Ctrl+F`): la barra de
  búsqueda aparece en la barra de estado, se **resaltan todas las
  coincidencias** (la actual en naranja), con las **flechas** ◀ ▶, `Enter`
  o `F3` / `Mayús+F3` se va de una a otra («3 de 12»), y `Esc` la cierra.
  Las citas plegadas que tienen algo de lo buscado se despliegan solas. Lo
  buscado sigue valiendo al pasar a otro tema.
- **En todos los grupos y canales** (`Ctrl+Mayús+F` o el botón *Buscar*):
  por asunto, por autor o en el texto, en todo, solo en Usenet o solo en
  los canales. Busca en lo que ya está bajado (todas las entradas de los
  canales y, en Usenet, los encabezados y los mensajes ya leídos), en un
  hilo aparte, y muestra los **temas** con el grupo, el autor, la última
  actividad y cuántos mensajes coinciden. Con doble clic se abre el tema
  con las coincidencias resaltadas.
- Nunca importan las mayúsculas ni las tildes: «camara» encuentra
  «Cámara».

**Grupos enteros, para leer sin conexión**
- Clic derecho en un grupo → **Mantener todo el grupo bajado**: se bajan
  todos los mensajes, no solo los que se abren, y después también los
  nuevos de cada actualización. Así se lee sin conexión y la búsqueda en
  el texto cubre todo el grupo. **Bajar todos los mensajes ahora** lo hace
  una sola vez.
- Va en segundo plano, por tandas y de los más nuevos a los más viejos,
  con el avance en la barra de estado. Si abrís un tema mientras tanto,
  pasa adelante. Los que el servidor ya no tiene se saltean.
- La lista de grupos enteros está en `~/.config/otternews/completos.conf`
  y va en el respaldo.

**El tema abierto**
- Como **conversación** (por fecha, aclarando a quién responde cada uno) o
  como **árbol** de respuestas con sangría (`Ctrl+T` cambia).
- Abrir un tema lo da por leído, como en un foro; los mensajes que eran
  nuevos quedan marcados con «● nuevo» y la vista **baja hasta el primero**.
  Si llegan respuestas mientras está abierto, se agregan sin perder el
  lugar.
- **Citas** en colores por nivel; las de más de 4 líneas van **plegadas**
  («▸ 7 líneas más de la cita», clic para verlas). La **firma** va atenuada.
- Opción de **texto de ancho fijo**, para el arte ASCII.

**Publicar**
- **Responder** (al mensaje en el que hiciste clic, o al último) y **crear
  temas**, en texto plano UTF-8. La respuesta lleva el `References`
  completo (RFC 5537), va a los grupos del `Followup-To` si lo tiene, y se
  puede poner un `Followup-To` propio.
- Asuntos y nombres con tildes o emojis se codifican según la RFC 2047.
- Opción de ajustar las líneas a 72 columnas al publicar (las citas y la
  firma no se tocan). Avisa si el grupo es moderado o de solo lectura.
- Lo que publicás no aparece como nuevo.

**MIME**
- RFC 2047 en encabezados, **quoted-printable**, **base64**, cualquier
  charset (sin charset declarado se prueba UTF-8 y si no Windows-1252),
  **format=flowed**, y **multipart**: se muestra la parte de texto y se
  avisa qué adjuntos no se muestran. Los mensajes que solo traen HTML se
  pasan a texto.

**Caché y marcas de leído**
- La red trabaja en **un hilo por servidor**: la ventana nunca se traba, y
  los mensajes que abrís pasan adelante de las actualizaciones. Busca
  mensajes nuevos cada 10 minutos (o con `F5`).
- Encabezados y mensajes quedan en `~/.local/share/otternews/<servidor>/`:
  sin conexión se puede leer lo ya bajado. Los mensajes que no se abren en
  90 días se borran solos.
- Suscripciones y marcas de leído en **formato .newsrc** clásico
  (`~/.config/otternews/newsrc-<servidor>`), para llevarlas a otro programa
  o traerlas de uno.

**Canales RSS y Atom**
- Abajo de los servidores está **Canales RSS**: cada canal se lee como un
  grupo de solo lectura, con sus entradas como temas, los no leídos, la
  búsqueda y «Todo leído» igual que en los grupos.
- **Agregar canal** (`Ctrl+L`, el botón *Canal RSS* o clic derecho en
  *Canales RSS*): sirve la dirección del canal o la de la **página del
  sitio**, si anuncia su canal (`<link rel="alternate">`). Sin `https://`
  escrito se prueba con cifrado y, si no anda, sin cifrar.
- **RSS 2.0, RSS 1.0 (RDF) y Atom**, con `content:encoded`, `dc:creator`,
  `xml:base` y contenido XHTML. El HTML de cada entrada **pasa a texto**:
  párrafos, citas, listas, `[imagen: …]` y los enlaces numerados al pie.
- Las direcciones `http(s)://` del texto (también en los grupos) se abren
  con un clic; **Abrir** (`Ctrl+R` en un canal) lleva la entrada al
  navegador.
- Se actualizan con los grupos (cada 10 minutos, o `F5`) en un hilo
  aparte, con pedidos condicionales (ETag / Last-Modified) y gzip: si el
  canal no cambió, no se baja de nuevo. Se guardan las últimas 500
  entradas de cada uno.
- Clic derecho en un canal: actualizar, marcar todo leído, abrir el sitio,
  **cambiar el nombre** o quitarlo.
- **Importar y exportar OPML** (*Archivo*), para traer o llevar la lista
  de canales de otro lector.

**Respaldo de la configuración**
- *Archivo → Exportar configuración* guarda en un solo archivo de texto
  (permisos 0600) los servidores con sus identidades y certificados
  aceptados, las suscripciones y marcas de leído de cada uno, los canales
  RSS y las preferencias. Las **contraseñas** van solo si marcás la casilla (quedan
  en texto plano dentro del archivo).
- *Archivo → Importar configuración* **no borra nada**: los servidores que
  ya tenés (mismo servidor, puerto y usuario) se actualizan, los demás se
  agregan, y las suscripciones y marcas de leído se juntan con las que ya
  había. Las preferencias se usan si querés.

**Llevar todo a otra PC** (cifrado, con contraseña)
- *Archivo → Exportar todo (para otra PC)* (`Ctrl+Mayús+E`) arma **un
  solo archivo cifrado** con la configuración completa (servidores,
  identidades, **contraseñas**, certificados, marcas de leído, grupos
  enteros, canales, preferencias) y, si querés, **la caché** (los mensajes
  y entradas ya bajados, para seguir leyendo sin conexión en la PC nueva).
- Se cifra con **GnuPG** en modo simétrico (AES-256, la contraseña pasa
  por SHA-512 con 65 millones de vueltas) con una contraseña que elegís al
  exportar, de al menos 8 caracteres. tar y gpg trabajan unidos por una
  tubería: lo que no está cifrado nunca se escribe en el disco, y la
  contraseña le llega a gpg por un descriptor aparte, no por la línea de
  comandos. **Sin la contraseña el archivo no se puede abrir.**
- *Archivo → Importar todo* (`Ctrl+Mayús+I`) en la PC nueva: pide la
  contraseña, lo descifra en una carpeta aparte, lo revisa y recién
  entonces reemplaza lo que haya. Si ya había algo, **no se borra**: queda
  en `~/.config/otternews.anterior` y `~/.local/share/otternews.anterior`.
  Después OtterNews se reinicia solo, ya con todo.
- Es un `.tar.gz.gpg` común, así que también se abre a mano:

  ```sh
  gpg -d otternews-todo-2026-12-23.tar.gz.gpg | tar xz
  # quedan config/ (para ~/.config/otternews) y cache/ (para ~/.local/share/otternews)
  ```

## Atajos de teclado

| Tecla | Función | Tecla | Función |
|---|---|---|---|
| `F5` | Buscar mensajes nuevos | `Ctrl+T` | Conversación / árbol |
| `Ctrl+Alt+H` | Barra de herramientas compacta | | |
| `Ctrl+N` | Nuevo tema | `Ctrl+H` | Solo temas con nuevos |
| `Ctrl+R` | Responder | `Ctrl+Espacio` | Siguiente tema con nuevos |
| `Ctrl+Enter` | Publicar (al redactar) | `Ctrl+U` | Marcar el tema como no leído |
| `Ctrl+F` | Buscar en el tema | `Ctrl+Mayús+M` | Marcar todo el grupo como leído |
| `F3` / `Mayús+F3` | Coincidencia siguiente / anterior | `Ctrl+K` | Filtrar los temas |
| `Ctrl+Mayús+F` | Buscar en todos los grupos y canales | `Ctrl+Mayús+E` / `Ctrl+Mayús+I` | Exportar / importar todo |
| `Ctrl+G` | Grupos del servidor | `Ctrl+P` | Preferencias |
| `Ctrl+L` | Agregar canal RSS | `Ctrl+Q` | Salir |

Con el botón derecho: sobre un grupo, actualizar, nuevo tema, marcar todo
como leído, mantenerlo bajado entero o desuscribirse; sobre un canal, actualizar, marcar todo leído,
abrir el sitio, cambiar el nombre o quitarlo; sobre un tema, responder (o
abrir la entrada) o marcarlo como leído o no leído.

## Dependencias

| Paquete | Versión mínima | Slackware 15 |
|---|---|---|
| GTK+ 2 | 2.24 | `gtk+2` (serie l) |
| GLib/GIO | 2.58 | `glib2` (serie l) |
| glib-networking | — | `glib-networking` (serie l): SSL/TLS y STARTTLS |
| libxml2 | 2.9 | `libxml2` (serie l): canales RSS/Atom y OPML |
| GnuPG y tar | — | `gnupg2` (serie n) y `tar` (serie a), solo para *Exportar/Importar todo*; se usan los programas, no hace falta compilar con nada |
| certificados raíz | — | `ca-certificates` (serie n): para verificar los servidores |
| gettext | — | `gettext-tools` (serie d): traducciones, opcional |

Todo viene en la instalación completa de Slackware 15.0, de 32 o 64 bits.
Sin glib-networking el programa compila y funciona, pero solo con
servidores sin cifrar (el `Makefile` avisa si no lo encuentra). Para
comprobarlas:

```sh
pkg-config --modversion gtk+-2.0 gio-2.0 libxml-2.0
```

**Debian / Ubuntu**

```sh
sudo apt install build-essential pkg-config gettext libgtk2.0-dev libxml2-dev \
    glib-networking ca-certificates
```

## Instalar

La forma fácil, desde la carpeta del código:

```sh
./install.sh                  # compila e instala en /usr/local
./install.sh --deps           # además instala lo que falte (Debian/Ubuntu)
./install.sh --prefix /usr    # en otro lugar
./install.sh --jobs 2         # compila de a dos archivos (por defecto, de a uno)
```

`install.sh` detecta el sistema y revisa las dependencias. Si falta algo,
dice qué instalar; con `--deps` lo instala solo con `apt` en
Debian/Ubuntu. En Slackware no hace falta, porque ya viene todo. Pide la
contraseña de root (con `sudo` o `su`) solo para el paso de instalar.

Queda en el menú, en *Internet*, con su ícono en todos los tamaños.

**A mano, con make**

```sh
make
sudo make install             # PREFIX=/usr/local por defecto
```

**Paquete de Slackware (SlackBuild)**

```sh
./install.sh --package
```

Eso usa `slackbuild/build-all.sh`: arma el `.tgz` de
OtterNews con `slackbuild/otternews.SlackBuild` y lo instala con `upgradepkg`.
Los paquetes quedan en `/tmp`. El SlackBuild detecta solo si la máquina es
i586/i686 (32 bits) o x86_64, y también sirve suelto, al estilo
SlackBuilds.org, con `otternews-0.3.0.tar.gz` en `slackbuild/`.

## Desinstalar

```sh
./uninstall.sh                # quita lo que instaló install.sh o el paquete
./uninstall.sh --purge        # además borra tu configuración (pregunta antes)
```

Si se instaló como paquete de Slackware, `uninstall.sh` usa `removepkg`
(también se puede correr `removepkg otternews` directamente). Si se instaló a
mano: `sudo make uninstall`, con el mismo `PREFIX`.

`--purge` borra `~/.config/otternews` y `~/.local/share/otternews`: los
servidores, las contraseñas guardadas, las suscripciones y la caché. Lo que
está en los servidores no se toca.

## Compilar y probar

```sh
make
./otternews
```

Para probar sin red hay un servidor NNTP de juguete, con grupos y temas de
ejemplo (respuestas anidadas, citas, firmas, quoted-printable, base64,
format=flowed y un adjunto):

```sh
make test-server          # escucha en 127.0.0.1:11119, sin cifrar
make test-server-tls      # STARTTLS en 11119 y SSL/TLS directo en 11563
tests/fake-nntpd -a ana:secreto    # pide usuario y contraseña
tests/fake-nntpd -d 150 -g         # lento y con artículos que «expiraron»,
                                   # para probar bajar un grupo entero
```

y en OtterNews se agrega el servidor `127.0.0.1`, puerto `11119`, *sin
cifrar* (o *STARTTLS*; o puerto `11563` con *SSL/TLS*). La versión con
cifrado usa un certificado autofirmado que hace `openssl` la primera vez,
así que OtterNews pide aceptarlo: sirve para probar ese aviso. Lo que se
publica queda en memoria mientras el servidor corre.

Las pruebas del núcleo (MIME, fechas, hilos, .newsrc, respaldo, HTML a
texto, RSS/Atom/OPML y el cliente HTTP contra un servidor de juguete
propio, con redirecciones, gzip, pedazos y 304, la búsqueda sin tildes y
exportar todo cifrado e importarlo, también con la contraseña equivocada)
se corren con `make check`.

Para instalarlo, ver *Instalar* arriba.

### Dónde guarda cada cosa

```
~/.config/otternews/servers.conf        servidores e identidades (sin contraseñas)
~/.config/otternews/passwords           contraseñas, permisos 0600
~/.config/otternews/newsrc-<servidor>   suscripciones y marcas de leído (.newsrc)
~/.config/otternews/otternews.conf      preferencias y estado de la ventana
~/.config/otternews/feeds.conf          canales RSS (título y dirección)
~/.config/otternews/completos.conf      grupos que se bajan enteros
~/.config/otternews/newsrc-rss          entradas leídas de los canales
~/.local/share/otternews/<servidor>/    caché: lista de grupos, encabezados y mensajes
~/.local/share/otternews/rss/           caché de los canales
```

La caché se puede borrar cuando quieras: se vuelve a bajar.

### Ícono

Hay dos dibujos, los dos en `data/icons/make_icons.py`, el mismo archivo en
los ocho programas de la familia, así todos siguen siendo del mismo juego
(estilo GNUstep / WindowMaker: luz arriba a la izquierda, sombra suave y
contorno fino):

- **El ícono** (`otternews.svg` y PNG de 16 a 256 px): un foro (BBS): la
  ventana con la barra verde azulada y tres hilos, cada uno con su avatar de
  color, en grande y llenando el cuadrado, con la nutria chico abajo a la
  izquierda. De 16 a 24 px va sin el animalito y con el contorno más grueso.
  Es el de la ventana, la barra de tareas, el menú y el dock de WindowMaker:
  cada programa de la familia tiene su forma y su color, para reconocerlo de
  un vistazo.
- **El logo** (`otternews-logo.svg` y PNG de 48 a 256 px): el animal grande, de
  perfil, con su objeto. Va en *Ayuda → Acerca de* y en este README.

<p align="center"><img src="data/icons/hicolor/48x48/apps/otternews.png" alt="ícono a 48 px" width="48" height="48"> &nbsp; <img src="data/icons/hicolor/24x24/apps/otternews.png" alt="ícono a 24 px" width="24" height="24"> &nbsp; <img src="data/icons/hicolor/16x16/apps/otternews.png" alt="ícono a 16 px" width="16" height="16"> &nbsp; &nbsp; &nbsp; <img src="data/icons/hicolor/64x64/apps/otternews-logo.png" alt="logo" width="64" height="64"></p>
<p align="center"><sub>El ícono a 48, 24 y 16 px (como en la barra de tareas) y el logo.</sub></p>

Para retocarlos se edita ese archivo y se corre `make icons`.
Necesita `rsvg-convert` (librsvg, serie l de Slackware; `librsvg2-bin` en
Debian/Ubuntu). `python3 data/icons/make_icons.py --hoja logos.png` dibuja
los ocho juntos, íconos y logos.

## Idiomas

| Idioma | Código |
|---|---|
| Español | `es` |
| English (idioma base del código) | `en` |
| Português (Brasil) | `pt` |
| Français | `fr` |
| Italiano | `it` |
| Deutsch | `de` |

OtterNews usa el idioma del sistema (`LANG`). Para probar otro sin cambiar
nada:

```sh
LANGUAGE=fr otternews
```

Si el idioma del sistema no está en la lista, aparece en inglés. Las
traducciones están en `po/` y se compilan con `msgfmt` (paquete
`gettext-tools` en Slackware, `gettext` en Debian/Ubuntu); sin él, el
programa se compila igual, pero solo en inglés. Las correcciones son
bienvenidas: se editan en `po/LANG.po` y se prueban con `make` y
`./otternews`, que encuentra solo las traducciones de la carpeta `locale/`.
Después de cambiar textos en el código, `make pot` actualiza la plantilla
y los `.po`.

## Plan

1. ~~Lector: servidores, grupos, temas tipo foro, conversación y árbol~~ ✔
2. ~~Responder y crear temas, MIME, caché, marcas de leído en .newsrc~~ ✔
3. ~~SSL/TLS y STARTTLS probados de punta a punta, servidores tilde ya
   cargados, exportar e importar la configuración~~ ✔
4. ~~Canales RSS y Atom, OPML~~ ✔
5. Importar y exportar el `.newsrc` de otros lectores (tin, slrn)
6. Marcar temas para seguir, filtro de autores y asuntos (kill-file)
7. Cancelar y reemplazar mensajes propios (Cancel, Supersedes)
8. Firmar con OpenPGP, como PelicanMail

## Estructura

```
data/            logo (PNG de 16 a 256 px y SVG, dibujado en
                 data/icons/make_icons.py), lanzador .desktop, captura
install.sh       compila e instala (revisa las dependencias; --deps, --package)
uninstall.sh     desinstala (make uninstall o removepkg; --purge)
slackbuild/      SlackBuild para hacer el paquete .tgz, y build-all.sh
tests/           pruebas del núcleo (make check) y servidor NNTP de juguete,
                 con STARTTLS y SSL/TLS (make test-server-tls)
src/main.c       arranque
src/mainwin.c    ventana: menús, barra, servidores y grupos, lista de temas,
                 búsqueda, contraseñas y certificados
src/threadview.c el tema abierto: conversación o árbol, citas plegadas, firma,
                 buscar y resaltar como en un navegador
src/compose.c    redactar: tema nuevo o respuesta
src/serverdlg.c  servidores: lista, alta, edición, «Probar conexión»
src/feeddlg.c    canales: agregar (con búsqueda), renombrar, quitar, OPML
src/searchdlg.c  buscar en todos los grupos y canales (en un hilo aparte)
src/offline.c    grupos que se bajan enteros
src/migrate.c    exportar e importar todo, cifrado con gpg
src/groupsdlg.c  lista de grupos del servidor, búsqueda y suscripciones
src/sync.c       un hilo por servidor (y uno para los canales), cola de
                 trabajos con prioridad
src/nntp.c       cliente NNTP sobre GIO (TLS, STARTTLS, AUTHINFO, OVER…)
src/mime.c       encabezados, RFC 2047, QP, base64, charsets, flowed,
                 multipart, fechas, citas y armado del artículo
src/threader.c   temas a partir de los encabezados (algoritmo de JWZ)
src/http.c       cliente HTTP/1.1 sobre GIO (TLS, redirecciones, gzip,
                 chunked, pedidos condicionales)
src/feed.c       RSS 2.0, RSS 1.0, Atom y OPML con libxml2
src/feeds.c      lista de canales y entradas guardadas como artículos
src/store.c      caché en disco
src/newsrc.c     suscripciones y marcas de leído (.newsrc)
src/server.c     servidores: servers.conf, passwords, servidores conocidos
src/backup.c     exportar e importar la configuración
src/prefs.c      preferencias
src/icons.c      íconos de la barra de herramientas dibujados con cairo
```

## Apoyá el proyecto

Este programa y los demás de la familia son software libre, hechos en
Uruguay en mis ratos libres. Si te sirven y querés ayudar a que la manada
siga creciendo, podés hacer una donación por PayPal:

<p align="center"><a href="https://www.paypal.com/donate/?hosted_button_id=79X56QG5C8SQ6"><img src="https://img.shields.io/badge/Donar_con-PayPal-00457C?style=for-the-badge" alt="Donar con PayPal"></a></p>

También ayuda mucho avisar de errores, proponer mejoras o sumar una
traducción. ¡Gracias!
