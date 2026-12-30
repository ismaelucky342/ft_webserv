# Sesiones en Webserv

[Volver al README](../README.md)

Webserv crea una sesión en la primera petición HTTP completa que pueda asociar a un servidor virtual. La respuesta incluye una cookie `WEBSERV_SID_<puerto>` con un identificador aleatorio de 64 caracteres hexadecimales. El navegador la devuelve en `Cookie` y Webserv actualiza la última actividad de la sesión. La sesión puede reutilizarse desde otra conexión TCP.

Las cookies ausentes, desconocidas, malformadas o duplicadas provocan la creación de una sesión y el envío de una cookie nueva. Webserv decide qué IDs existen. Las peticiones que el servidor rechaza durante el parseo, la selección del servidor virtual o la validación del cuerpo carecen de sesión.

## Probar la sesión

Desde la raíz del proyecto, ejecuta `make` y arranca `./webserv sesion-local.conf`. Abre [el servidor de prueba](http://127.0.0.1:18081/) en el navegador. La raíz redirige a `/cgi-bin/session.py`, donde aparece «¡Hola, sesión …!» con el ID completo. Al recargar la página, el ID se mantiene mientras la sesión siga activa y el navegador conserve la cookie.

**Solo para pruebas.** Un script del mismo origen puede leer el ID del HTML y reutilizar la sesión aunque la cookie tenga `HttpOnly`. Evita publicar este CGI o compartir capturas del saludo.

En otra terminal puedes comprobar la reutilización de la cookie sin imprimir el ID.

```sh
(
    jar=$(mktemp)
    trap 'rm -f -- "$jar"' EXIT
    url=http://127.0.0.1:18081/cgi-bin/session.py

    curl -fsS --cookie-jar "$jar" --dump-header - --output /dev/null "$url" |
        awk 'tolower($0) ~ /^set-cookie: webserv_sid_18081=/ { print "Webserv creó una sesión" }'
    curl -fsS --cookie "$jar" --dump-header - "$url" |
        awk 'tolower($0) ~ /^set-cookie: webserv_sid_18081=/ { print "Webserv cambió la sesión" }
             /<h1>¡Hola, sesión / { print "Sesión activa" }'
)
```

La primera petición muestra «Webserv creó una sesión». La segunda muestra «Sesión activa» sin emitir otra cookie nativa. Si reinicias Webserv entre ambas peticiones, la segunda también muestra «Webserv cambió la sesión».

## Ciclo de vida y límites

- El almacén mantiene hasta **4096 sesiones por servidor virtual y puerto**. Cada colección usa una lista ordenada por actividad y un índice común por ID. Al alcanzar el límite se expulsa la sesión menos reciente de esa colección.
- Una sesión caduca después de **30 minutos de inactividad**. Al reiniciar Webserv se vacía todo el almacén. La cookie usa `Path=/`, `HttpOnly` y `SameSite=Lax`, sin dominio ni fecha de caducidad explícita. El nombre incluye el puerto porque los navegadores comparten cookies entre puertos de un mismo host.
- Webserv genera los IDs con bytes de `/dev/urandom` y vigila su descriptor con el mismo `poll()` de los sockets y los CGI. Solo activa esa lectura si una petición necesita un ID y se ha agotado la reserva. Si la fuente falla, las peticiones que requieran una sesión nueva reciben `503`. Las sesiones vigentes pueden seguir usándose.
- Varias peticiones simultáneas sin cookie pueden crear sesiones independientes. Cada petición se resuelve con la cookie que trae.

## Acceso desde C++

`SessionManager::create()` devuelve la sesión recién creada. `SessionManager::touch()` busca el ID en su ámbito, renueva la actividad y devuelve el mismo objeto. Ambas funciones devuelven un `const Session *`, o `NULL` si la operación falla. Puedes consultar el objeto con `getId()`, `getCreatedAt()` y `getLastActivity()`.

El puntero es válido mientras el gestor conserve esa sesión. Para guardar su estado más tiempo, puedes copiar el objeto con `Session copia(*sesion)` después de comprobar el puntero. La copia conserva los valores de ese instante. Webserv guarda en cada petición una copia del ID para poder terminarla aunque el gestor elimine la sesión.

## Acceso desde CGI

Webserv pasa al CGI el ID validado mediante `WEBSERV_SESSION_ID`, incluso si acaba de crearlo. Los scripts pueden leer este valor y Webserv conserva el control del almacén. `HTTP_COOKIE` conserva las cookies de aplicación. Webserv filtra las cookies con prefijo `WEBSERV_SID_` tanto al preparar `HTTP_COOKIE` como al procesar las cabeceras `Set-Cookie` del CGI.

Las respuestas que establecen una cookie nativa y las respuestas CGI de una sesión llevan `Cache-Control: no-store`. El servidor evita volcar las cabeceras y los cuerpos de las peticiones en depuración. Mantén el ID fuera de los registros y de las páginas de la aplicación. El saludo de `session.py` es una excepción para pruebas.

El CGI recibe el mismo ID que el cliente. Un script con acceso a ese valor puede reutilizarlo. HTTP transmite la cookie sin cifrar. Usa esta versión para sesiones anónimas en entornos de confianza, sin cuentas, permisos ni datos sensibles.

## Pruebas

Ejecuta `make test-session` para comprobar caducidad, expulsión, cookies y generación de identificadores. `make test` ejecuta también la suite de integración, que comprueba la reutilización, el reinicio y la compatibilidad con los CGI y el resto de rutas.
