# Tester E2E de webserv (`make test`)

Tester propio que mezcla los casos del **tester oficial** (`tester`/`cgi_tester`),
los requisitos de **CGI** y los puntos de la **hoja de evaluación** de webserv.

No necesita dependencias externas: usa solo **Python 3** (biblioteca estándar)
y el binario `./webserv` compilado.

## Uso

Desde la raíz del repositorio:

```sh
make test
```

El target compila `webserv` si hace falta, ejecuta `make test-session` y arranca
`tests/e2e/run.py`. El tester:

1. Crea un entorno temporal aislado con fixtures (`YoupiBanane`, scripts CGI,
   páginas estáticas, ficheros para `DELETE`/subida, etc.).
2. Genera una configuración propia con puertos libres (`127.0.0.1:<puerto>`),
   un servidor con límite de body, otro para virtual host, etc.
3. Arranca `./webserv` con esa configuración, redirige su log a un fichero
   temporal y espera a que escuche.
4. Ejecuta las suites de pruebas y muestra cada resultado.
5. Para el servidor y borra el entorno temporal (también si hay fallos).

El código de salida es `0` si todas las pruebas dan `OK` y `1` si alguna da `KO`.

## Formato de salida

Cada sección aparece en un recuadro coloreado y cada prueba se identifica como
`PRUEBA <SECCIÓN> testN`:

```text
╔══════════════════════════════════════════════════════════════╗
║                       PRUEBA GET CGI                         ║
╚══════════════════════════════════════════════════════════════╝

[PRUEBA GET CGI test1] GET CGI con query string
    [OK] GET con query llega al CGI como QUERY_STRING
```

Si algo falla se muestra en rojo `[KO]` junto con el error concreto de
webserv (código de estado recibido, body resumido, cabecera que falta,
timeout, etc.). Al final hay un resumen con el total, los `OK`, los `KO` y
el detalle de las pruebas fallidas.

## Secciones

| Sección | Qué comprueba |
|---|---|
| `PRUEBA README` | Primera línea obligatoria, secciones `Description`/`Instructions`/`Resources` y explicación del uso de IA. |
| `PRUEBA CONFIG` | Página de error personalizada y por defecto, `client_max_body_size` (200 B, 101 B y 50 B), rutas a directorios distintos, index por defecto y `allowed_methods`. |
| `PRUEBA CONFIG INVÁLIDA` | Rechazo con error de configuraciones inválidas: `listen`/`server_name` duplicados, location duplicada, directiva desconocida, `cgi` incompleta y `client_max_body_size` inválido. |
| `PRUEBA PUERTOS` | Varios puertos e interfaces (`127.0.0.1` y `127.0.0.2`) sirviendo sitios distintos, virtual host en el mismo `interface:puerto` y lanzamiento de un segundo `webserv` sobre el mismo puerto. |
| `PRUEBA GET` | GET estáticos y casos del tester oficial (`YoupiBanane`), `Content-Type`/`Content-Length`, fichero de 100 KB, fichero vacío y 403 sin permisos. |
| `PRUEBA HEAD` | HEAD no permitido devuelve 405; HEAD permitido devuelve las mismas cabeceras que GET sin body. |
| `PRUEBA GET CGI` | Query string, ausencia de query, directorio de ejecución, `PATH_INFO`, cabeceras `HTTP_*`, cabeceras CGI propias, `Set-Cookie`, `Status` válido y mal formado, redirect 302, flujo de cookies y varios intérpretes (Python/shell). |
| `PRUEBA POST` | POST sin CGI (`/post_body`) vacío, con body y método no permitido. |
| `PRUEBA POST CGI` | POST con `Content-Length`, `chunked`, `cgi_tester` con body pequeño/grande (200 KB), cabecera especial y `youpla.bla`. |
| `PRUEBA DELETE` | DELETE permitido (204), no permitido (405 + `Allow`) e inexistente (404). |
| `PRUEBA CGI ERRORES` | Script CGI con error (500), bucle infinito (504) y servidor vivo después. |
| `PRUEBA BONUS` | Cookies de aplicación y múltiples sistemas CGI (Python, shell y `cgi_tester`). |
| `PRUEBA SUBIDA` | Subida de un fichero con POST y recuperación con GET. |
| `PRUEBA NAVEGADOR` | `autoindex`, redirección 301, `Content-Type`/`Content-Length`, keep-alive + pipelining y HTTP/1.0. |
| `PRUEBA ERRORES HTTP` | Método desconocido (501), petición malformada (400), HTTP/1.1 sin `Host` (400) y servidor vivo. |
| `PRUEBA SESIONES` | Alta y reutilización, sustitución de cookies inválidas, aislamiento, lectura desde CGI, peticiones fragmentadas, pipelining y expulsión al alcanzar el límite en RAM. |
| `PRUEBA STRESS` | Concurrencia ligera con disponibilidad >= 99,5 %, memoria residente estable, `siege -b` real en dos rondas consecutivas y servidor vivo. |
| `PRUEBA REINICIO DE SESIONES` | Pérdida de sesiones tras reiniciar Webserv y ausencia de IDs en el registro de depuración. |

## Requisitos y notas

- Necesita `python3` disponible en el `PATH` (o `make test PYTHON=/ruta/python3`).
- El binario `cgi_tester` se copia del repositorio a un directorio temporal con
  permiso de ejecución; si no existe, las pruebas que lo usan darán `KO` con
  un mensaje explícito.
- La prueba de `siege` requiere el binario `siege` en el `PATH`. Si no está
  instalado dará `KO` con las instrucciones de instalación; no se marca como
  `OK` sin haberlo ejecutado.
- Los scripts CGI de prueba usan `python3` como intérprete.
- El bucle infinito tarda lo que tarde el timeout de CGI del servidor (10 s
  ahora mismo), así que la suite completa tarda unos segundos de más.
- El tester usa `Connection: close` y sigue redirecciones en GET como haría un
  navegador, salvo en las pruebas que comprueban explícitamente el 301.
- No modifica el repositorio: todo lo que crea vive en un directorio temporal
  fuera del árbol de trabajo (`/tmp/webserv_e2e_*`).
