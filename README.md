*This project has been created as part of the 42 curriculum by mvidal-h, ismherna, ide-dieg.*

# ft_webserv

An HTTP/1.1 web server written from scratch in C++98.

## Description

`ft_webserv` is a non-blocking HTTP/1.1 server in the spirit of nginx, built
entirely from scratch in C++98 (only the C++ standard library and POSIX
system calls are used, no external libraries).

Main features:

- Event-driven, non-blocking I/O with a single `poll()` loop.
- Configuration file with an nginx-like syntax: multiple `server` blocks,
  `location` blocks, virtual hosts, multiple listening interfaces/ports,
  custom error pages, redirects, `autoindex`, upload directories and CGI.
- Archivos estáticos con `GET`, borrado con `DELETE` y subidas o ejecución de CGI
  con `POST`. `HEAD` devuelve las cabeceras de `GET`.
- CGI/1.1 support (e.g. Python scripts) using non-blocking pipes.
- Sesiones nativas en RAM, con cookie de sesión y acceso de lectura al ID desde CGI.
- HTTP/1.0 and HTTP/1.1, keep-alive and pipelining, chunked request bodies,
  `Content-Length` bodies, client body size limits, client timeouts and
  directory autoindexing.
- Strict request parsing: header name/value validation, rejection of
  obsolete line folding, duplicate-header handling and limits against
  malformed or oversized requests.

## Instructions

### Compilation

```sh
make        # builds ./webserv
make re     # rebuilds everything
make clean  # removes object files
make fclean # removes object files and the binary
```

### Installation

There is nothing to install: just build the binary with `make`. The only
requirements are a C++98 compiler (`c++`), `make` and a POSIX-compliant
system (Linux/macOS). CGI scripts need their own interpreter (for example
`python3`) configured in the configuration file.

### Execution

```sh
./webserv path/to/config.conf
```

A configuration file is mandatory. `webserv.conf` (and the other
`webserv*.conf` files in the repository) are example configurations.

Example:

```sh
make
./webserv webserv.conf
# in another terminal
curl -i http://127.0.0.1:8080/
```

The provided evaluation binaries (`tester`, `cgi_tester`) can be executed
after giving them execution permission (`chmod +x tester cgi_tester`).

### Probar POST desde el navegador

Desde la raíz del proyecto, arranca el servidor con [`webserv_post.conf`](webserv_post.conf).

```sh
make
./webserv webserv_post.conf
```

Abre [http://127.0.0.1:8081/](http://127.0.0.1:8081/) y prueba los dos
formularios. El límite por petición es de 1 MiB.

- **Enviar texto** envía el cuerpo a `/post` y muestra `204 No Content`.
- **Subir archivo** envía los bytes a `/uploads/<nombre>` y muestra `201 Created`.
  Comprueba el archivo en `www/post/uploads/`, fuera del directorio público.
  Repite la subida con el mismo nombre para obtener `409 Conflict`.

### Subida de archivos con POST

Habilita `POST` con `allowed_methods` y fija el directorio de destino con
`upload_store`. El directorio debe existir, estar bajo control del administrador,
ser escribible por el proceso de `webserv` y estar fuera de los directorios CGI.
Esta configuración guarda `POST /uploads/ejemplo.txt` en
`./demo-post/uploads/ejemplo.txt`. Como `root` también sitúa esa URL en el mismo
archivo, `GET` puede recuperarlo.

```nginx
server {
    listen 127.0.0.1:8081;
    root ./demo-post;

    location /uploads {
        allowed_methods GET POST;
        upload_store ./demo-post/uploads;
    }
}
```

Guarda la configuración como `post.conf` en la raíz del proyecto. Crea el
directorio de subida y arranca el servidor.

```sh
mkdir -p ./demo-post/uploads
make
./webserv post.conf
```

Desde otra terminal, envía el contenido directamente en el cuerpo de la petición
y recupera el archivo con `GET`.

```sh
curl -i --data-binary 'Contenido de ejemplo' http://127.0.0.1:8081/uploads/ejemplo.txt
curl -i http://127.0.0.1:8081/uploads/ejemplo.txt
```

La subida devuelve `201 Created` respetando `client_max_body_size`. El nombre
admite letras ASCII, números, guiones, guiones bajos y puntos interiores. Un
nombre inválido devuelve `400 Bad Request` y un destino existente devuelve
`409 Conflict`. Si la ruta permite `POST` y no tiene CGI ni `upload_store`, el
servidor acepta la petición con `204 No Content`.

### Debug output

The server is silent by default. The internal debug traces can be enabled
with the `WEBSERV_DEBUG` environment variable:

```sh
WEBSERV_DEBUG=1 ./webserv webserv.conf
```

### Pruebas automáticas

Además del `test-cgi` aislado y de los binarios oficiales (`tester` y
`cgi_tester`), el repositorio incluye un tester E2E propio con salida
coloreada y detalle concreto de cada fallo:

```sh
make test
```

Mezcla casos del tester oficial, CGI y de la hoja de evaluación (configuración,
métodos, subidas, errores, redirecciones, virtual hosts y un stress ligero) y
arranca/para su propio `webserv` con una configuración temporal. Guía completa
en [`tests/e2e/README.md`](tests/e2e/README.md).

## Documentación

- [Sesiones en Webserv](docs/sesiones.md) explica el ciclo de vida, los límites y cómo probar una sesión con `curl`.
- [Pruebas E2E](tests/e2e/README.md) describe las suites de integración y cómo ejecutarlas.

## Resources

References used during the project:

- [RFC 9110 - HTTP Semantics](https://www.rfc-editor.org/rfc/rfc9110)
- [RFC 9112 - HTTP/1.1](https://www.rfc-editor.org/rfc/rfc9112)
- [RFC 3875 - The Common Gateway Interface (CGI) Version 1.1](https://www.rfc-editor.org/rfc/rfc3875)
- [nginx documentation](https://nginx.org/en/docs/) (configuration, `autoindex`, `location` matching)
- `man` pages: `socket(2)`, `poll(2)`, `stat(2)`, `recv(2)`, `send(2)`, `waitpid(2)`, `pipe(2)`, `dup2(2)`, `execve(2)`
- [cppreference.com](https://en.cppreference.com) for C++98 reference
- The 42 `webserv` subject and the evaluation sheets

### AI usage

AI was used as an assistant during the project, mainly for:

- Code review and security hardening of the HTTP request parser
  (header validation, obsolete line folding, duplicate headers, request
  smuggling vectors, connection header semantics).
- Debugging sessions against the official `tester`, including the analysis
  of its expected status codes.
- Writing and improving documentation and comments (this README and the
  tester result notes).

All AI-assisted changes were reviewed, tested and validated by the team
members with the official tester and manual tests before being kept.
