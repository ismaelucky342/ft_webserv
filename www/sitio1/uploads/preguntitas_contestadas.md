He revisado `www/sitio1/uploads/preguntitas.md` contra el código actual (`main`, commit `4aa4433`). No he modificado código.

**Resumen:** hay varios puntos que sí están cubiertos, pero quedan fallos reales y riesgos importantes que no se están gestionando.

---

## 1. Errores reales / prioridad alta

### 1.1 `waitpid()` bloqueante al recibir EOF del CGI
* **Dónde:** `CgiHandler::readFromStdout()` (`srcs/cgi/CgiHandler.cpp:181-203`), `reapChild()` (`:268-275`), `terminate()` (`:239-247`).
* **Qué pasa:** Al leer EOF de `stdout` se llama a `reapChild()`, que ejecuta `waitpid(_pid, &status, 0)` bloqueante. Si el CGI cierra `stdout` pero sigue ejecutándose, el servidor se queda bloqueado dentro del bucle de `poll()`, congelando a todos los clientes.
* **Además:** Se ignora el valor de retorno de `waitpid()`, se hace `_pid = -1` siempre (también si devolvió `-1`/`EINTR`) y no se comprueba el estado de salida del hijo. Riesgo de zombis/orfandad y de no detectar fallos reales de ejecución.
* **Propuesta:** Separar “EOF de stdout” de “hijo recogido”; usar `waitpid(..., WNOHANG)` y reintentar `EINTR`; conservar el PID mientras siga vivo; recoger en el bucle principal. En `terminate()`, comprobar `kill()` y no bloquear. Considerar `WNOHANG` también tras `SIGKILL`.
* **Afecta:** `CgiHandler`, `Server::runLoop`, `Server::~Server`, `checkCgiTimeouts`.

### 1.2 `fcntl()` de los pipes sin comprobar y sin `F_GETFL`
* **Dónde:** `CgiHandler::setupParent()` (`srcs/cgi/CgiHandler.cpp:117-135`), llamado desde `start()` (`:26-59`).
* **Qué pasa:** Se hace `fcntl(fd, F_SETFL, O_NONBLOCK)` sin consultar flags previos ni comprobar errores. Si falla, `start()` devuelve `true` con un pipe bloqueante y el servidor puede bloquearse en `read`/`write`. Tampoco se limpia el hijo si falla la preparación en el padre.
* **Propuesta:** `F_GETFL` → añadir `O_NONBLOCK` → `F_SETFL`; comprobar cada resultado; cambiar `setupParent()` a `bool`; si falla, cerrar pipes, matar/recoger al hijo y devolver `false` desde `start()`.

### 1.3 `dup2()` sin comprobar en el hijo
* **Dónde:** `CgiHandler::runChild()` (`srcs/cgi/CgiHandler.cpp:66-112`).
* **Qué pasa:** Se ignoran los retornos de las dos llamadas a `dup2()`. Si una falla, el hijo continúa con `chdir()`, construye el entorno y llama a `execve()` pudiendo ejecutar el CGI conectado a los descriptores originales del servidor (`stdout`/`stdin` erróneos).
* **Propuesta:** Comprobar `dup2()` y, si falla, `_exit(1)` antes de continuar. Revisar también `close()` de los extremos sobrantes.

### 1.4 El hijo hereda descriptores del servidor
* **Dónde:** `CgiHandler::runChild()` (`srcs/cgi/CgiHandler.cpp:66-112`); los descriptores se crean en `Server.cpp` (`poll`/sockets) y `Client`.
* **Qué pasa:** Solo se cierran los cuatro extremos de los pipes. El proceso CGI hereda sockets de escucha, sockets de clientes, ficheros abiertos y otros pipes CGI. Puede mantener conexiones abiertas, agotar límites del sistema y dificultar la detección de desconexiones; también es una superficie de seguridad.
* **Propuesta:** Marcar con `FD_CLOEXEC` los descriptores del servidor al crearlos (`fcntl(fd, F_SETFD, FD_CLOEXEC)`; verificar que `fcntl` está permitido por el *subject*, ya se usa) y/o cerrar en el hijo todos los descriptores no necesarios después de `dup2()`. No asumir que solo hay que cerrar los pipes.

### 1.5 `SIGPIPE` heredado por el CGI
* **Dónde:** `srcs/signals.cpp:26` (`signal(SIGPIPE, SIG_IGN)`), `CgiHandler::runChild()`.
* **Qué pasa:** `SIG_IGN` se conserva a través de `execve()`. El CGI ejecuta con `SIGPIPE` ignorada, distinto del comportamiento normal de un programa Unix; puede recibir `EPIPE` en vez de terminar al escribir a un pipe cerrado.
* **Propuesta:** En el hijo, antes de `execve()`, restaurar `signal(SIGPIPE, SIG_DFL)`; no tocar el tratamiento global del servidor.

### 1.6 Errores en `stdin` CGI: `POLLHUP`/`POLLERR` y escrituras `<= 0`
* **Dónde:** `Server::handleCgiEvent()` (`srcs/server/Server.cpp:1402-1421`) y `CgiHandler::writeToStdin()` (`srcs/cgi/CgiHandler.cpp:153-172`).
* **Qué pasa:** Ante `POLLHUP`/`POLLERR` en `stdin` se sigue llamando a `writeToStdin()`. Si el hijo cerró `stdin` o murió y `write()` devuelve `-1`/`0` (p. ej. `EPIPE`), no se cierra `_stdinFd` ni se retira del `poll()`; el descriptor puede seguir generando eventos y provocar un bucle de CPU/espera hasta el timeout.
* **Propuesta:** En `POLLHUP`/`POLLERR` de `stdin` cerrar `stdin` y `removePollFd()`; si `write()` no avanza, no dejarlo eternamente registrado como `POLLOUT`. Sin usar `errno` para dirigir el flujo si el *subject*/eval lo prohíbe (el eval pide no usar `errno` tras `read`/`recv`/`write`/`send` para control; se puede tratar el evento de `poll` y el progreso).

### 1.7 Duplicados y mayúsculas en cabeceras CGI
* **Dónde:** `CgiHandler::splitOutput()` (`srcs/cgi/CgiHandler.cpp:391-432`), `Server::buildCgiResponse()` (`srcs/server/Server.cpp:1549-1585`) y `HTTPResponse::setHeader()` (`srcs/http/HTTPResponse.cpp:135`).
* **Qué pasa:**
  * `splitOutput()` guarda `headers[key] = value` usando el nombre sin normalizar ni recortar; duplica mayúsculas/minúsculas y sobrescribe silenciosamente duplicados.
  * No valida nombre/valor de cabecera CGI; ignora líneas sin `:` y devuelve `true` siempre. Una cabecera malformada o un nombre con espacios puede acabar en la respuesta.
  * `HTTPResponse` usa un `std::map<std::string, std::string>` con nombres en minúsculas: no puede representar varias `Set-Cookie` independientes; la segunda sobrescribe a la primera.
  * `Content-Type` y `content-type` pueden coexistir en el mapa de salida CGI y colisionar al construir la respuesta.
  * **Escenario:** CGI que emite dos `Set-Cookie` o cabeceras repetidas con distinto *casing*; se pierde una cookie/cabecera. CGI malicioso/erróneo que emite una cabecera con `\r` o nombre inválido puede corromper la respuesta.
* **Propuesta:** Validar y normalizar nombres (*trim*, minúsculas), rechazar/descartar líneas malformadas y valores con caracteres de control; definir una política clara de duplicados CGI. Para múltiples `Set-Cookie`, cambiar la representación de cabeceras de `HTTPResponse` a una lista de pares/`multimap`, revisando todos los constructores de respuestas. No reutilizar sin más `HTTPRequestParser::handleDuplicateHeader()`; es otro contexto.

### 1.8 Cabecera `Status`: débilmente validada
* **Dónde:** `Server::buildCgiResponse()` (`srcs/server/Server.cpp:1559-1575`).
* **Qué pasa:** `std::istringstream >> code` acepta `404abc` como `404`, ignora valores como `999`/`40`/vacío (dejando `200 OK`) y acepta cualquier número entre `100` y `599` aunque no exista en `HTTPStatus` (por ejemplo `302` no está en el enum actual y `getStatusMessage()` devuelve `"Unknown Status Code"`).
* **Propuesta:** Parsear de forma estricta (token numérico completo de 3 dígitos y, si acaso, texto de razón), validar contra una tabla/`HTTPStatus` soportada y decidir comportamiento para códigos desconocidos (extender `HTTPStatus` o responder `500`/`502`). Revisar `HTTPStatus.hpp`/`cpp` junto con la tabla de códigos.

### 1.9 Respuestas de error CGI ignoran `error_page`
* **Dónde:** `Server::finishCgi()` (`srcs/server/Server.cpp:1442-1471`), `failCgi()` (`:1476-1487`), `checkCgiTimeouts()` (`:1512-1542`).
* **Qué pasa:** Usan `createDefaultErrorPage(...)` directamente, no `createErrorResponse(...)`; por tanto, los errores derivados de CGI (timeout `504`, salida vacía `500`, fallo de pipe/`POLLERR`) no respetan las páginas `error_page` configuradas en el servidor, a diferencia de los errores HTTP normales.
* **Propuesta:** Resolver la configuración efectiva del cliente y construir la respuesta con `createErrorResponse()` desde `Server`; mantener `CgiHandler` sin depender de `Config`. Valorar si el error debe forzar `Connection: close` o mantener *keep-alive*. Guardar la configuración/host de la petición mientras el CGI está activo o recalcularla desde el cliente antes de resetearlo.

---

## 2. Riesgos importantes

### 2.1 Memoria sin límite
* **Dónde:** `CgiHandler::_rawOutput` (`readFromStdout`), `_pendingBody` (`setupParent`), `Server::readFromClient()` (`srcs/server/Server.cpp:349-377`) y el `recvBuffer` del `Client` (`Client.hpp`).
* **Qué pasa:**
  * Un CGI que escribe indefinidamente hace crecer `_rawOutput` sin límite hasta agotar memoria (el timeout de 10 s no impide que escriba cientos de MB).
  * Mientras un CGI está activo, `readFromClient()` sigue añadiendo datos al `recvBuffer` del cliente sin tope; un cliente puede mandar datos *pipelined* continuamente y hacer crecer el buffer.
  * El body de la petición se copia varias veces (`Request::body`, `HTTPRequest::_body`, `_pendingBody`, luego respuesta/serialización).
  * `buildCgiResponse` también duplica el body (`splitOutput` → `body` → `HTTPResponse::_body` → `sendBuffer`).
* **Propuesta:** Imponer límite configurable/razonable al tamaño de salida CGI y a datos pendientes por cliente; no copiar bodies innecesariamente; liberar `_pendingBody` tras enviarlo; documentar si el límite de body del CGI es el mismo `client_max_body_size` o uno propio. En `readFromClient`, si hay CGI activo, o bien dejar de leer hasta terminar o limitar el buffer y cerrar/error `413` si se supera.

### 2.2 Cabeceras *hop-by-hop* de CGI reenviadas
* **Dónde:** `Server::buildCgiResponse()` (`srcs/server/Server.cpp:1559-1585`).
* **Qué pasa:** Solo se filtran `Status` y `Content-Length`. Si el CGI devuelve `Connection`, `Transfer-Encoding`, `Keep-Alive`, `Upgrade`, `TE`, `Trailer` o `Location` inesperada, se reenvían tal cual, aunque el servidor ya decide el *framing* y añade su propio `Content-Length`. Puede producir respuestas contradictorias o problemas de *framing*/*smuggling* con clientes intermedios.
* **Propuesta:** Filtrar cabeceras *hop-by-hop* controladas por el servidor (y decidir política para `Location`); no permitir que el CGI imponga `Transfer-Encoding`/`Connection` en respuestas que serializa el servidor. Contrastar con el *subject* antes de ampliar reglas.

### 2.3 Timeout CGI y timeout de cliente
* **Dónde:** `include/cgi/CgiHandler.hpp:121` (`TIMEOUT_SECONDS = 10`), `Server::checkCgiTimeouts()` (`srcs/server/Server.cpp:1512-1542`), `Server::checkClientTimeouts()` (`srcs/server/Server.cpp:560-576`).
* **Qué pasa:** `TIMEOUT_SECONDS` es fijo a 10 s; en el *stress* del tester oficial con cuerpos de 100 MB concurrentes puede matar CGIs legítimos (`504`). Además, `checkClientTimeouts()` no excluye clientes con CGI activo: si un CGI supera `CLIENT_TIMEOUT` (30 s), se desconecta al cliente y se limpia el CGI, aunque el timeout CGI sea mayor. Actualmente `10 < 30` tapa el caso normal, pero es una interacción frágil y bloqueante (`terminate()` → `waitpid`).
* **Propuesta:** Decidir si el timeout CGI debe ser configurable o al menos suficientemente alto para la evaluación; no aplicar timeout de cliente mientras haya CGI pendiente (o actualizar/posponer la actividad del cliente), y hacer que la expiración no bloquee en `waitpid`.

### 2.4 Ruta relativa del intérprete CGI
* **Dónde:** `LocationParser::parse()` (`srcs/config/LocationParser.cpp:75-82`) normaliza pero no fuerza rutas absolutas para `cgi`; `CgiHandler::runChild()` hace `chdir(scriptDir)` antes de `execve(execPath)` (`srcs/cgi/CgiHandler.cpp:66-112`).
* **Qué pasa:** Si en la configuración se usa un intérprete relativo (p. ej. `./python3` o `cgi_tester`), después del `chdir()` se resuelve respecto al directorio del script, no respecto al directorio del servidor/configuración; puede fallar o ejecutar otro binario. El script se ejecuta en su directorio (correcto), pero el intérprete debería resolverse antes.
* **Propuesta:** Resolver/validar la ruta del intérprete antes del `fork`/`chdir` o exigir ruta absoluta en configuración (si el *subject* lo permite). No dejar que el `chdir()` del script altere la resolución del intérprete.

### 2.5 `PATH_INFO`, `CONTENT_LENGTH`, `HTTP_CONTENT_*` en el entorno CGI
* **Dónde:** `CgiHandler::buildEnv()` (`srcs/cgi/CgiHandler.cpp:287-373`), `Server::tryStartCgi()` (`srcs/server/Server.cpp:1277-1287`).
* **Qué pasa:**
  * `buildEnv` calcula `requestPath = scriptName + pathInfo` y exporta `PATH_INFO=requestPath`, es decir, la ruta completa del script, no la parte posterior al script. El comentario dice que se hizo así para satisfacer al `cgi_tester` oficial, pero rompe la semántica CGI/1.1 para scripts que esperan `PATH_INFO=/extra`. Es un punto que depende del *subject*/pruebas oficiales: no cambiarlo sin comprobar el `cgi_tester`.
  * `CONTENT_LENGTH` solo se añade si `!request.body.empty()`. Un `POST` con `Content-Length: 0` (body vacío) no lleva `CONTENT_LENGTH=0`; algunos scripts fallan o esperan la variable.
  * El bucle de cabeceras exporta también `HTTP_CONTENT_LENGTH` y `HTTP_CONTENT_TYPE`, duplicando las variables especiales `CONTENT_LENGTH` y `CONTENT_TYPE`. Revisar qué espera el *subject*/`cgi_tester`; lo habitual es no duplicar esas dos.
  * `PATH_TRANSLATED` se construye como `scriptPath + pathInfo`; conviene revisar si debe ser `document_root + pathInfo` o la ruta traducida real.
* **Propuesta:** Alinear con CGI/1.1 y con el `cgi_tester` oficial (probarlo antes de tocar); exportar `CONTENT_LENGTH=0` cuando haya header `Content-Length` o método con body; excluir `content-type`/`content-length` del bucle `HTTP_*` o documentar la decisión. Probar scripts que lean `PATH_INFO` y `CONTENT_LENGTH`.

### 2.6 `HEAD`/`DELETE` sobre CGI
* **Dónde:** `Server::tryStartCgi()` (`srcs/server/Server.cpp:1234-1303`), `Server::processNextRequest()` (`:638`).
* **Qué pasa:** `tryStartCgi()` se ejecuta para cualquier método permitido en una *location* con extensión CGI. Si una *location* CGI permite `DELETE` o `HEAD`, un `DELETE` puede acabar ejecutando el script en vez de borrar un fichero y un `HEAD` ejecuta el CGI; el resultado depende de la configuración. Para el caso normal `allowed_methods GET POST` no ocurre, pero es una decisión implícita que conviene validar.
* **Propuesta:** Decidir y documentar si solo `GET`/`POST` pueden lanzar CGI; si no, al menos pruebas explícitas de `HEAD`/`DELETE` sobre recursos `.py`/`.bla`. En `prepareResponseForSending()` ya se elimina el body de `HEAD`, pero conviene comprobar que el `Content-Length` de un CGI sea el que tendría `GET`.

---

## 3. Puntos correctos / ya cubiertos

* **Separación conceptual:** `CgiHandler` no depende de `Config`/`HTTPRequest`; `Server` construye `HTTPResponse`.
* `tryStartCgi()` hace `findLocation()`, `EffectiveConfig`, comprobación de extensión, `stat()` de fichero regular y normalización con `pathUtils::normalizePath()` que rechaza `..` fuera del `root`.
* Métodos no permitidos devuelven `405` con `Allow` (fuera de CGI); el *HTTP parser* separa *query string* y valida cabeceras.
* `POLLNVAL` en CGI se atiende; `disconnectClient()` llama a `cleanupCgi()`; `cleanupCgi` marca los *fds* como `-1` y `delete` llama a `terminate()`.
* `writeToStdin` maneja escrituras parciales con `_bodyBytesSent`; `readFromStdout` acumula lecturas y el servidor llama a `readFromStdout` también con `POLLHUP` para drenar `stdout`.
* `buildCgiResponse` recalcula `Content-Length` y no confía en el del CGI; `splitOutput` detecta separadores `\r\n\r\n` y `\n\n`.
* En `Server::runLoop` se evita procesar una segunda petición mientras hay CGI activo y se conserva el orden; las peticiones *pipelined* se procesan después de resetear el cliente en `writeToClient`.
* `CgiHandler::start()` limpia los pipes si falla `pipe()`/`fork()`; `terminate()` es idempotente en el caso normal (aunque con los problemas de `waitpid`/`kill` anteriores).
* `HTTPRequestParser` ya tiene una política de duplicados para peticiones (no se debe reutilizar directamente en respuestas CGI; `Set-Cookie` necesita tratamiento propio).

---

## 4. Depende del *subject* / no tocar sin contrastar

1. **`PATH_INFO` completo vs sufijo:** El `cgi_tester` oficial exige que `PATH_INFO` coincida con la ruta de `REQUEST_URI`; CGI/1.1 espera el sufijo posterior al script. Hay que decidir según la evaluación y probar con el `cgi_tester` antes de cambiarlo.
2. **Enlaces simbólicos:** `normalizePath()` no resuelve *symlinks*; un enlace dentro del `root` puede apuntar fuera y `stat`/`execve` lo siguen. El propio prompt ya lo señala como pendiente; no afirmar que está resuelto si `lstat`/`realpath` no están permitidos por el *subject*. Documentarlo como limitación o validar con funciones permitidas.
3. **Cabeceras CGI duplicadas y `Set-Cookie`:** Decidir si se tolera, se combina o se rechaza una salida CGI incorrecta; no está claro que el *subject* exija rechazarla. Lo que sí conviene es no perder cookies válidas.
4. **`HTTP_CONTENT_TYPE`/`HTTP_CONTENT_LENGTH`:** Verificar si el `cgi_tester` oficial espera esas variables o solo `CONTENT_TYPE`/`CONTENT_LENGTH`; no duplicar a ciegas.
5. **Timeout CGI fijo de 10 s:** El *subject* no fija un valor; si el *stress* de la evaluación usa CGIs lentos, valorar hacerlo configurable o aumentarlo sin romper la respuesta de error `504`.

---

## 5. Orden de implementación recomendado

1. **Bloqueos y procesos:** `reapChild()` con `WNOHANG`/`EINTR`, separar EOF de recogida, `terminate()` sin bloquear, comprobar `kill`/`waitpid`.
2. **Arranque seguro del hijo:** `setupParent()` con `F_GETFL`/`F_SETFL` y errores, `dup2()` comprobado, cierre/`CLOEXEC` de descriptores heredados, `SIGPIPE` a `SIG_DFL`.
3. **Pipes:** Manejo correcto de `POLLHUP`/`POLLERR` en `stdin`, cierre de `stdin` y retirada de `poll`, `write()` sin progreso, memoria acotada de `stdout`/`pending`/`recvBuffer`.
4. **Salida CGI:** Validación estricta de `Status`, cabeceras malformadas/duplicadas, `Set-Cookie` múltiples (impacto en `HTTPResponse`), filtrado de *hop-by-hop* y páginas de error configuradas.
5. **Entorno/HTTP:** Revisar `PATH_INFO`, `CONTENT_LENGTH`, `HTTP_CONTENT_*`, intérprete relativo, política `HEAD`/`DELETE` sobre CGI y timeout de cliente/CGI.
6. **Pruebas de regresión:** Añadir a `make test` casos de CGI que cierra `stdout` y sigue vivo, CGI que cierra `stdin` antes de leer todo, salida CGI enorme, dos `Set-Cookie`, cabeceras malformadas, `Status` inválido, `Content-Length` erróneo, CGI lento + cliente timeout, *pipelining* detrás de CGI y `HEAD` CGI.