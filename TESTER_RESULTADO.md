# Resultado de los testers de evaluación

Fecha: 2026-12-14

Alcance: `tester` y `cgi_tester` oficiales de 42, ejecutados contra una
instancia local de `webserv`. Las peticiones **POST quedan fuera del
alcance de este documento** (solo se cubren GET, HEAD y DELETE).

## Estado de los puntos pendientes

### 1. HEAD no está implementado - RESUELTO

- **Síntoma original:** `HEAD /` devolvía `501 Not Implemented` y el tester
  abortaba con `FATAL ERROR ON LAST TEST: bad status code`.
- **Solución:** `HEAD` se añadió al enum (`includes/http/HTTPMethods.hpp`),
  al parser (`srcs/http/HTTPRequestParser.cpp`), a las conversiones
  (`srcs/http/HTTPMethods.cpp`) y al despacho (`srcs/server/Server.cpp`).
  Cuando está permitido, se atiende como un `GET` pero la respuesta se
  serializa sin body conservando todas las cabeceras, incluido
  `Content-Length` (`prepareResponseForSending`).
- **Matiz importante:** el tester oficial espera `405 Method Not Allowed`
  para `HEAD /` cuando la location solo declara `GET` (verificado
  desensamblando el binario: `HeadExpectedStatus` se llama con `405`).
  Por eso `HEAD` solo se permite si se declara explícitamente en
  `allowed_methods`. El tester ya no se detiene en esta prueba.

### 2. Directorio sin index devuelve 403 y el tester espera 404 - RESUELTO

- **Síntoma original:** `GET /directory/Yeah` respondía `403 Forbidden`;
  el tester esperaba `404`.
- **Solución (commit `9287584`, Miguel):** en `handleGet`, cuando falta el
  index y `autoindex` está desactivado se lanza `NOT_FOUND`
  (`srcs/server/Server.cpp`).
- `/directory` y `/directory/nop` siguen respondiendo `200` porque tienen
  `youpi.bad_extension` como index.

### 3. Logs de depuración masivos - RESUELTO

- **Síntoma original:** 10.400 peticiones GET generaban unos 39 MB de log.
- **Solución:** las trazas de depuración se canalizan por `DEBUG_OUT`
  (`includes/debug.hpp`), que descarta la salida salvo que se arranque el
  servidor con `WEBSERV_DEBUG=1`. El servidor es silencioso por defecto:
  200 peticiones GET apenas generan 64 bytes de log (los dos mensajes de
  arranque). Con `WEBSERV_DEBUG=1 ./webserv webserv.conf` se recuperan
  todas las trazas para depurar.

### 4. README obligatorio de la evaluación - RESUELTO

- **Solución:** `README.md` cumple el formato exigido:
  - Primera línea en cursiva:
    `*This project has been created as part of the 42 curriculum by mvidal-h, ismherna, ide-dieg.*`
  - Secciones `Description`, `Instructions` (compilación, instalación y
    ejecución) y `Resources`, incluida la explicación del uso de la IA y
    para qué partes se usó.

## Comprobaciones que pasan

- `GET /` y `GET /directory` (con redirección).
- `GET /directory/youpi.bad_extension`.
- `GET /directory/youpi.bla` (CGI, tras el arreglo).
- `GET /directory/nop`, `/directory/nop/` y `other.pouic`.
- `404` esperados de `oulalala` y `other.pouac`.
- `GET /directory/Yeah/not_happy.bad_extension`.
- `HEAD /` en el tester oficial (devuelve `405` cuando solo se permite
  `GET`, que es lo que espera el tester).
- Método desconocido (`FOO`) devuelve `501` sin provocar un crash.
- Concurrencia GET: 10.400 peticiones con 20 hilos y 6.400 peticiones a
  `/directory/nop` con 128 hilos, sin cuelgues y con memoria estable
  (~4,7 MB de RSS).

## Observaciones

- El tester ya no se detiene en `HEAD`. El siguiente fallo es la prueba
  `POST /directory/youpi.bla` con un body de 100 MB (CGI), fuera del
  alcance de este documento.
- **Semántica de `root` en locations:** `normalizePath()` concatena
  `root + URI`. Por eso para que `/directory/` sirviera `YoupiBanane` se
  usó un enlace `tester_root/directory -> ../YoupiBanane`. Si en la
  evaluación se configura `root` apuntando directamente a `YoupiBanane`
  para `location /directory`, las pruebas de directorio fallarían. Hay que
  decidir si se mantiene esta semántica tipo nginx o se implementa un
  comportamiento tipo `alias` para las locations.
