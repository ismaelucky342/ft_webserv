# Resultado de los testers de evaluación

Fecha: 2026-12-14

Alcance: `tester` y `cgi_tester` oficiales de 42, ejecutados contra una
instancia local de `webserv`. Las peticiones **POST quedan fuera

## Pendiente

### 1. HEAD no está implementado

- **Síntoma:** `HEAD /` devuelve `501 Not Implemented`. El tester aborta:

  ```text
  Test HEAD http://127.0.0.1:8099/
  FATAL ERROR ON LAST TEST: bad status code
  ```

- **Causa:** el parser solo acepta `GET`, `POST` y `DELETE`
  (`srcs/http/HTTPRequestParser.cpp:374`), el enum no tiene `HEAD`
  (`includes/http/HTTPMethods.hpp:19`) y el despacho solo contempla `GET` y
  `DELETE` (`srcs/server/Server.cpp:833-837`).
- **Esperado:** `HEAD` debe responder como `GET` pero sin body, conservando
  las cabeceras y el `Content-Length`. Debe permitirse donde se permite
  `GET`, aunque la location solo declare `GET`.
- **Efecto:** el tester se detiene aquí y no llega al resto de pruebas.

### 2. Directorio sin index devuelve 403 y el tester espera 404

- **Síntoma:** `GET /directory/Yeah` redirige a `/directory/Yeah/` y
  responde `403 Forbidden`. El tester espera `404`.
- **Causa:** cuando falta el index y `autoindex` está desactivado se lanza
  `FORBIDDEN` (`srcs/server/Server.cpp:885-891`).
- **Esperado:** `404 Not Found` en ese caso. Ojo: `/directory` y
  `/directory/nop` sí tienen `youpi.bad_extension` como index y deben
  seguir respondiendo `200`.

### 3. Logs de depuración masivos

- **Síntoma:** 10.400 peticiones GET generaron unos 39 MB de log. El stress
  del tester (~107.000 peticiones) generaría del orden de 400 MB y
  sobrecoste innecesario.
- **Causa:** quedan trazas de depuración en el bucle de eventos y en el
  manejo de peticiones: `---- BEFORE POLL ----`, `poll() returned`,
  `Local interface`, `Location found`, `ROOT/PATH/SRC`, etc.
  (`srcs/server/Server.cpp:163,167,725,822,854-859,916-918`).
- **Acción:** eliminarlas o condicionarlas a una opción de depuración antes
  de la evaluación.

### 4. README obligatorio de la evaluación

- **Síntoma:** el `README.md` actual solo tiene dos líneas
  (`# ft_webserv` y una descripción breve).
- **Impacto:** la evaluación exige un formato concreto y su ausencia pone
  la nota a 0 aunque el tester pase.
- **Requisitos:**
  - Primera línea en cursiva y con el formato exacto:
    `*This project has been created as part of the 42 curriculum by <login1>[, <login2>[, <login3>[...]]].*`
  - Sección `Description`.
  - Sección `Instructions` (compilación, instalación y ejecución).
  - Sección `Resources`, con referencias y explicación de cómo se usó la IA
    y para qué partes.

## Comprobaciones que pasan

- `GET /` y `GET /directory` (con redirección).
- `GET /directory/youpi.bad_extension`.
- `GET /directory/youpi.bla` (CGI, tras el arreglo).
- `GET /directory/nop`, `/directory/nop/` y `other.pouic`.
- `404` esperados de `oulalala` y `other.pouac`.
- `GET /directory/Yeah/not_happy.bad_extension`.
- Método desconocido (`FOO`) devuelve `501` sin provocar un crash.
- Concurrencia GET: 10.400 peticiones con 20 hilos y 6.400 peticiones a
  `/directory/nop` con 128 hilos, sin cuelgues y con memoria estable
  (~4,7 MB de RSS).

## Observaciones

- El tester se detiene en la prueba de `HEAD`, por lo que las pruebas
  posteriores se reprodujeron a mano en el mismo orden.
- El binario `tester` no traía permiso de ejecución; conviene dejarlo
  ejecutable o documentar el `chmod`.
- **Semántica de `root` en locations:** `normalizePath()` concatena
  `root + URI`. Por eso para que `/directory/` sirviera `YoupiBanane` se
  usó un enlace `tester_root/directory -> ../YoupiBanane`. Si en la
  evaluación se configura `root` apuntando directamente a `YoupiBanane`
  para `location /directory`, las pruebas de directorio fallarían. Hay que
  decidir si se mantiene esta semántica tipo nginx o se implementa un
  comportamiento tipo `alias` para las locations.
