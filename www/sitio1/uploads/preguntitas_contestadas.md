# Revisión técnica contestada — integración CGI en webserv (42)

- **Fecha:** 2026-12-15
- **Base analizada:** rama `main`, commit `4aa4433`
- **Referencias contrastadas:** `preguntitas.md`, `Webserv.pdf` (`subject` 09.2026) y `eval.txt`
- **Alcance:** diagnóstico estático de la integración CGI actual. No se ha modificado código.
- **Archivo revisado:** conviven en `www/sitio1/uploads/`.

---

## Resumen ejecutivo

La integración CGI está funcional y bien encaminada: `CgiHandler` sigue separado de `HTTPRequest`/`Config`, el servidor vigila los pipes con el mismo `poll()`, se des-chunkea el body antes de pasarlo al CGI, se ejecuta el script en su directorio y `Server` construye la respuesta HTTP final.

Aun así, hay **fallos reales y riesgos importantes que todavía no se están gestionando**:

1. `waitpid()` bloqueante al recibir EOF del CGI (`CgiHandler.cpp`), que puede congelar el bucle de eventos si el script cierra stdout y sigue vivo.
2. `fcntl()` de los pipes sin `F_GETFL` ni comprobación de errores; `setupParent()` no puede fallar de forma controlada.
3. `dup2()` sin comprobar en el hijo.
4. Descriptores heredados por el CGI (sockets, clientes, ficheros, otros pipes) y `SIGPIPE` ignorada heredada.
5. Ante `POLLHUP`/`POLLERR` en stdin, el servidor sigue intentando escribir y no retira el fd del `poll()` si `write()` no progresa.
6. Cabeceras CGI duplicadas/malformadas: `splitOutput()` sobrescribe duplicados sin normalizar mayúsculas ni validar, y `HTTPResponse` (mapa con nombres en minúsculas) no puede emitir varias `Set-Cookie`.
7. Cabecera `Status:` validada de forma débil (`404abc` se acepta como 404; `999`/`40` se ignoran; códigos fuera de `HTTPStatus` acaban como `"Unknown Status Code"`).
8. Los errores CGI (`finishCgi`, `failCgi`, `checkCgiTimeouts`) usan `createDefaultErrorPage()` y no respetan `error_page`.
9. La salida del CGI (`_rawOutput`), el `recvBuffer` mientras hay CGI activo y varias copias del body no tienen límite de tamaño.
10. El servidor siempre espera EOF de stdout para cerrar la lectura, incluso aunque el CGI haya devuelto `Content-Length`; además `CONTENT_LENGTH=0` no se exporta y `HTTP_CONTENT_LENGTH`/`HTTP_CONTENT_TYPE` se duplican.

A continuación se detalla todo por categorías, indicando archivo/función, escenario, propuesta, impacto y prioridad.

---

## 1. Errores reales

### 1.1 `waitpid()` bloqueante y resultado ignorado (ARREGLADO A FALTA DE AUDITORIA FINAL)

- **Dónde:** `CgiHandler::readFromStdout()`, `CgiHandler::reapChild()`, `CgiHandler::checkTermination()`, `Server::finishCgi()` y `Server::checkCgiProcesses()`.
- **Corregido:** "salida completa" y "proceso recogido" son dos pasos independientes. En cuanto la salida está completa se responde al cliente; después el handler pasa a `_cgiReapers`, que recoge al hijo con `waitpid(..., WNOHANG)` en cada vuelta del loop. Si el hijo supera el timeout, se le envía `SIGKILL` y se recoge en una vuelta posterior.
- **Escenario cubierto:** un CGI cierra stdout y sigue ejecutándose; el cliente recibe su respuesta inmediatamente, el servidor sigue atendiendo otras peticiones y el hijo acaba recogido.
- **A tener en cuenta:** `terminate()` espera de forma bloqueante, pero solo desde el destructor y tras `SIGKILL`. El código de salida del CGI no se interpreta: si el script produjo salida, se responde con ella.
- **Afecta:** `CgiHandler`, `Server::runLoop`, `Server::~Server`.

### 1.2 `fcntl()` sin `F_GETFL` y sin comprobación de errores (ARREGLADO A FALTA DE AUDITORIA FINAL)

- **Dónde:** `CgiHandler::setupParent()` (`srcs/cgi/CgiHandler.cpp:117-135`), llamado desde `CgiHandler::start()` (`srcs/cgi/CgiHandler.cpp:26-59`).
- **Qué pasa:** se ejecuta `fcntl(fd, F_SETFL, O_NONBLOCK)` sin leer los flags actuales ni comprobar el resultado. Si `fcntl` falla, `start()` devuelve `true` con un pipe en modo bloqueante; después el servidor puede bloquearse en `write()`/`read()`.
- **Además:** `setupParent()` devuelve `void`; si falla la preparación en el padre no se cierra nada ni se mata/recoge al hijo ya creado por `fork()`.
- **Escenario:** error de `fcntl` (p. ej. fd inválido por un fallo previo) deja un CGI aparentemente arrancado pero con I/O bloqueante.
- **Propuesta:**
  - Consultar flags con `F_GETFL`, añadir `O_NONBLOCK` y aplicar con `F_SETFL`, comprobando cada retorno.
  - Hacer que `setupParent()` devuelva `bool` y que `start()` limpie pipes, mate/recoga al hijo y devuelva `false` si falla.
  - El subject incluye `fcntl` en la lista de funciones externas y menciona explícitamente `F_SETFL`/`O_NONBLOCK`/`FD_CLOEXEC`; respetar los flags permitidos según la plataforma.
- **Afecta:** `CgiHandler::start`, `CgiHandler::setupParent`, `Server::tryStartCgi`.
- **Prioridad:** imprescindible.

### 1.3 `dup2()` sin comprobar en el proceso hijo (ARREGLADO A FALTA DE AUDITORIA FINAL)

- **Dónde:** `CgiHandler::runChild()` (`srcs/cgi/CgiHandler.cpp:66-112`).
- **Qué pasa:** se ignoran los dos retornos de `dup2()`. Si uno falla, el hijo continúa con `chdir()`, construye el entorno y llama a `execve()`, pudiendo ejecutar el CGI con stdin/stdout incorrectos (o heredando los del servidor).
- **Propuesta:** comprobar cada `dup2()` y llamar a `_exit(1)` si falla. Revisar también errores de `close()` de los extremos sobrantes antes de continuar.
- **Afecta:** `CgiHandler::runChild`.
- **Prioridad:** imprescindible.

### 1.4 El hijo hereda descriptores del servidor; sin `FD_CLOEXEC` (ARREGLADO A FALTA DE AUDITORIA FINAL)

- **Dónde:** `CgiHandler::runChild()` (`srcs/cgi/CgiHandler.cpp:66-112`); creación de sockets/ficheros en `Server.cpp`/`ServerSocket.cpp`/`Client.cpp`.
- **Qué pasa:** solo se cierran los cuatro extremos de los pipes. El proceso CGI hereda sockets de escucha, sockets de clientes, ficheros abiertos y otros pipes CGI. Puede mantener conexiones abiertas, agotar descriptores, dificultar la detección de desconexiones y exponer recursos del servidor al proceso externo.
- **Propuesta:**
  - Marcar con `FD_CLOEXEC` los descriptores propiedad del servidor al crearlos (`fcntl(fd, F_SETFD, FD_CLOEXEC)`; `FD_CLOEXEC` aparece permitido en el subject).
  - En el hijo, además de los pipes, no dejar heredar extremos innecesarios.
  - No asumir que basta con cerrar los cuatro fds de los pipes.
- **Afecta:** `ServerSocket`, `Server` (sockets de aceptación/clientes y `fileFd` de `Client`), `CgiHandler`.
- **Prioridad:** imprescindible / seguridad y estabilidad.

### 1.5 `SIGPIPE` ignorada se hereda a través de `execve()` (ARREGLADO A FALTA DE AUDITORIA FINAL)

- **Dónde:** `srcs/signals.cpp:26` (`signal(SIGPIPE, SIG_IGN)`), `CgiHandler::runChild()` (`srcs/cgi/CgiHandler.cpp:66-112`).
- **Qué pasa:** el servidor ignora `SIGPIPE` para no morir al escribir a un pipe cerrado. El hijo hereda `SIG_IGN` y, como las disposiciones ignoradas se conservan tras `execve()`, el CGI se ejecuta con un comportamiento distinto del normal (recibe `EPIPE` en lugar de terminar por señal).
- **Propuesta:** en el hijo, antes de `execve()`, restaurar `signal(SIGPIPE, SIG_DFL)`. No cambiar el tratamiento global del servidor. `signal` está permitida en el subject.
- **Afecta:** `CgiHandler::runChild`.
- **Prioridad:** recomendable / alta (comportamiento estándar de CGI).

### 1.6 Errores en stdin CGI: `POLLHUP`/`POLLERR` y `write() <= 0` (ARREGLADO A FALTA DE AUDITORIA FINAL)

- **Dónde:** `Server::handleCgiEvent()` (`srcs/server/Server.cpp:1402-1421`), `CgiHandler::writeToStdin()` (`srcs/cgi/CgiHandler.cpp:153-172`).
- **Qué pasa:**
  - Para stdin, el servidor llama a `writeToStdin()` cuando aparecen `POLLOUT`, `POLLHUP` **o** `POLLERR`. Si el hijo cerró stdin o murió, `write()` puede devolver `-1` (p. ej. `EPIPE`) o `0`; la función no cierra `_stdinFd`. El descriptor sigue registrado en `poll()`, puede seguir generando `POLLHUP`/`POLLERR` y provocar un bucle de CPU/espera hasta que expire el timeout.
  - Si el CGI cierra stdin temprano y sigue vivo, el padre no detecta que ya no puede enviar el body.
- **Propuesta:**
  - En `POLLHUP`/`POLLERR` de stdin: cerrar stdin y retirar el fd de `poll()`.
  - Si `write()` devuelve `<= 0` sin progreso, no dejar el descriptor eternamente en `POLLOUT`; decidir cierre/error de envío.
  - Mantener la prohibición de usar `errno` tras `read/write/recv/send` para dirigir el flujo (el eval lo penaliza con 0).
- **Afecta:** `Server::handleCgiEvent`, `CgiHandler::writeToStdin`.
- **Prioridad:** imprescindible.

### 1.7 Cabeceras CGI duplicadas, mayúsculas y malformadas

- **Dónde:** `CgiHandler::splitOutput()` (`srcs/cgi/CgiHandler.cpp:391-432`), `Server::buildCgiResponse()` (`srcs/server/Server.cpp:1549-1585`), `HTTPResponse::setHeader()` (`srcs/http/HTTPResponse.cpp:135`).
- **Qué pasa:**
  - `splitOutput()` hace `headers[key] = value;` con el nombre **sin normalizar ni recortar espacios**, por lo que duplicados exactos se sobrescriben en silencio y `Content-Type`/`content-type` se guardan como claves distintas.
  - No valida nombre ni valor de cabecera: las líneas sin `:` se ignoran, una clave vacía puede acabar serializada como `": valor"`, y valores con `\r` interno/controles no se filtran.
  - Devuelve `true` siempre, incluso con cabeceras malformadas.
  - `HTTPResponse` almacena `std::map<std::string, std::string>` con nombres en minúsculas: **no puede representar varias `Set-Cookie` independientes**. La segunda sustituye a la primera.
- **Escenario:**
  - CGI que devuelve dos `Set-Cookie: ...` → se pierde una cookie.
  - CGI que devuelve `Content-Type: text/html` y `content-type: application/json` → colisión/orden indeterminado.
  - CGI con una línea malformada o nombre con espacios → cabecera inválida en la respuesta HTTP.
- **Propuesta:**
  - Normalizar nombres (trim + minúsculas) y validar caracteres de nombre/valor (rechazar o descartar controles/CR/LF/NUL).
  - Definir una política explícita para duplicados CGI (rechazar, combinar o conservar según el tipo). **No reutilizar directamente** `HTTPRequestParser::handleDuplicateHeader()`: las reglas de peticiones no son las de respuestas CGI.
  - Permitir múltiples cabeceras `Set-Cookie`: cambiar la representación de cabeceras de `HTTPResponse` (por ejemplo a `std::vector` de pares o multimap) y revisar todos los sitios que construyen respuestas. Impacto amplio, pero necesario si se quiere soportar cookies correctamente.
- **Afecta:** `CgiHandler::splitOutput`, `Server::buildCgiResponse`, `HTTPResponse`, pruebas y bonus de cookies.
- **Prioridad:** alta (especialmente `Set-Cookie` y malformadas; el resto puede graduarse).

### 1.8 `Status:` del CGI validado de forma débil (ARREGLADO A FALTA DE AUDITORIA FINAL)

- **Dónde:** `Server::buildCgiResponse()` (`srcs/server/Server.cpp:1559-1575`), `HTTPStatus.hpp` / `srcs/http/HTTPStatus.cpp`.
- **Qué pasa:** se usa `std::istringstream >> code` y se acepta cualquier entero entre 100 y 599:
  - `Status: 404abc` se acepta como 404 (el stream lee `404` y no comprueba el resto).
  - `Status: 999`, `Status: 40` o vacío se ignoran y la respuesta queda en `200 OK`.
  - Códigos válidos HTTP pero no presentes en `HTTPStatus` (p. ej. `302`) se castean a `HTTPStatus` y `getStatusMessage()` devuelve `"Unknown Status Code"`.
- **Propuesta:** parsear de forma estricta (token numérico completo de 3 dígitos y texto opcional de razón), comprobar que el código está soportado o ampliar `HTTPStatus`/`getStatusMessage()` de forma coherente, y responder con error si el `Status` CGI es inválido. Mantener el mensaje de estado generado por el servidor.
- **Afecta:** `Server::buildCgiResponse`, `HTTPStatus`.
- **Prioridad:** imprescindible.

### 1.9 Los errores CGI ignoran `error_page`

- **Dónde:** `Server::finishCgi()` (`srcs/server/Server.cpp:1442-1471`), `Server::failCgi()` (`srcs/server/Server.cpp:1476-1487`), `Server::checkCgiTimeouts()` (`srcs/server/Server.cpp:1512-1542`).
- **Qué pasa:** los tres caminos usan `createDefaultErrorPage(...)` en vez de `createErrorResponse(...)`. Errores como salida CGI vacía (500), fallo de pipe/POLLERR (500) o timeout (504) no respetan las páginas configuradas con `error_page`, a diferencia del resto de errores HTTP.
- **Propuesta:** resolver la configuración efectiva del cliente (antes de resetearlo o guardándola al lanzar el CGI) y construir la respuesta con `createErrorResponse()` desde `Server`. Mantener `CgiHandler` independiente de `Config` y `HTTPRequest`. Decidir también si estos errores deben cerrar la conexión o mantener keep-alive.
- **Afecta:** `Server` (gestión de errores CGI), posiblemente `Client`/estado por cliente.
- **Prioridad:** alta / integración.

### 1.10 Salida CGI: siempre se espera EOF aunque el CGI envíe `Content-Length` (ARREGLADO A FALTA DE AUDITORIA FINAL)

- **Dónde:** `CgiHandler::readFromStdout()` (`srcs/cgi/CgiHandler.cpp:181-203`), `Server::buildCgiResponse()` (`srcs/server/Server.cpp:1578-1584`).
- **Qué pasa:** el estado `DONE` solo se marca cuando `read()` devuelve `0` (EOF). El `Content-Length` que pueda devolver el CGI se ignora por completo. El subject dice: *“If no content_length is returned from the CGI, EOF will mark the end of the returned data”*; si el CGI sí devuelve `Content-Length`, el servidor podría considerar terminada la lectura al recibir esos bytes, sin esperar a que el script cierre stdout.
- **Escenario:** CGI que imprime cabeceras con `Content-Length`, escribe el body y luego hace `sleep()` sin cerrar stdout: el servidor espera al EOF/timeout aunque la respuesta ya esté completa.
- **Propuesta:** analizar las cabeceras CGI conforme llegan para detectar `Content-Length` y marcar la salida completa al recibir exactamente esos bytes (manteniendo la recogida del hijo separada y no bloqueante). Si no hay `Content-Length`, seguir usando EOF. Recalcular el `Content-Length` real de la respuesta HTTP como ya se hace.
- **Afecta:** `CgiHandler`, `Server::buildCgiResponse`.
- **Prioridad:** media-alta / contraste directo con el subject.

### 1.11 Intérprete CGI relativo y `chdir()` del hijo

- **Dónde:** `LocationParser::parse()` (rama `cgi`, `srcs/config/LocationParser.cpp`), `CgiHandler::runChild()` (`srcs/cgi/CgiHandler.cpp:66-112`).
- **Qué pasa:** `normalizeFileSystemPath()` normaliza la ruta del intérprete pero no la convierte en absoluta si ya es relativa. Después `runChild()` hace `chdir(scriptDir)` y ejecuta `execve(execPath)`. Un intérprete configurado como ruta relativa se resuelve respecto al directorio del script, no respecto al cwd del servidor/configuración; puede fallar o ejecutar un binario distinto.
- **Propuesta:** resolver la ruta del intérprete antes del `fork`/`chdir` o exigir ruta absoluta en configuración si el subject lo permite; el script sí debe seguir ejecutándose en su directorio.
- **Afecta:** `LocationParser`, `CgiHandler::runChild`, configuración.
- **Prioridad:** recomendable / alta según configuración.

---

## 2. Riesgos importantes

### 2.1 Memoria sin límite y copias redundantes (ARREGLADO A FALTA DE AUDITORIA FINAL)

- **Dónde:** `CgiHandler::readFromStdout()` y nuevas funciones de guardado de salida (`storeOutput`, `locateHeaders`, `spillBodyToFile`, `openBodyFile`...), `CgiHandler::closeStdin()`, `Server::handleCgiEvent()`, `Server::finishCgi()`, `Server::buildCgiResponse()`, `Server::tryStartCgi()`, `Server::checkClientTimeouts()`, `HTTPStatus` (nuevo 502).
- **Qué pasaba:**
  - `_rawOutput` crecía sin límite si el CGI escribía indefinidamente; el timeout de 10 s no impedía que en ese tiempo se consumieran cientos de MB.
  - Mientras un CGI estaba activo, `readFromClient()` seguía recibiendo y añadiendo datos al `recvBuffer` del cliente sin tope; un cliente malicioso podía hacerlo crecer con peticiones pipelined.
  - El body se copiaba varias veces (`HTTPRequest::_body`, `CgiHandler::Request::body`, `_pendingBody`, `body` de `splitOutput`, `HTTPResponse::_body`, `sendBuffer`).
- **Corregido:**
  - **Salida del CGI (híbrido memoria / fichero temporal):** las cabeceras del CGI se guardan en memoria. El body también, hasta **1 MiB**; a partir de ahí se pasa a un **fichero temporal** y se envía al cliente con el mismo mecanismo que los ficheros estáticos (`Client::setFile`), por bloques de `FILE_BUFFER_SIZE`. Tope total de **1 GiB**: si se supera (o el `Content-Length` anunciado ya lo supera) se responde **502 Bad Gateway**. Si no se puede crear o escribir el fichero, **500**. Ambos errores pasan por el `try/catch` de `handleCgiEvent()` y respetan `error_page` (ver 1.9).
  - **Fichero temporal sin funciones prohibidas:** `/tmp/webserv_cgi_<time>_<contador>` se abre dos veces con `open()` (escritura con `O_EXCL` y lectura, así la lectura empieza en el byte 0 sin `lseek()`), y el nombre se borra al momento con `std::remove()` (no hay `unlink()`). El contenido sigue accesible mientras haya fds abiertos y el sistema lo libera al cerrar el último: nunca quedan ficheros en `/tmp`, tampoco si el cliente se desconecta o el CGI falla. El subject permite `read`/`write` sobre ficheros regulares sin pasar por `poll()`.
  - **`Content-Length` del CGI (1.10) también en modo fichero:** se responde al recibir los bytes anunciados y se descarta lo sobrante.
  - **Salida sin cabeceras:** si llegan más de 16 KiB sin línea en blanco, se considera que el script no manda cabeceras y todo es body (igual que hacía `splitOutput()`). Así las cabeceras nunca crecen sin límite y no se rompe el soporte de CGIs sin cabeceras.
  - **`recvBuffer` (backpressure):** al arrancar el CGI, `tryStartCgi()` deja el socket del cliente sin eventos (`setPollEvent(fd, 0)`). Lo que envíe el cliente se queda en el buffer del kernel y TCP lo frena; `poll()` sigue avisando de `POLLHUP`/`POLLERR`. Al terminar el CGI se pasa a `POLLOUT` como antes. Mismo enfoque que nginx: no lee la siguiente petición mientras espera al upstream.
  - **Timeout de cliente vs CGI (parte de 2.3):** `checkClientTimeouts()` no se aplica a clientes con CGI en curso (manda el timeout del CGI) y `finishCgi()`/`sendCgiError()` reinician `lastActivity` al responder.
  - **Copias:** `_pendingBody` se libera en `closeStdin()` en cuanto termina de enviarse (con `std::string().swap()`, porque en C++98 `clear()` no libera la memoria). Los bodies grandes ya no pasan por `splitOutput`, `HTTPResponse::_body` ni `sendBuffer`.
- **Arreglado de paso (fallo no detectado antes):** dos peticiones CGI encadenadas en la misma conexión (pipelining) fallaban, incluso con CGIs pequeños: solo llegaba la primera respuesta. Tras enviarla, `writeToClient()` llamaba a `processNextRequest()`, que arrancaba el segundo CGI, pero el socket se quedaba en `POLLOUT` con el `sendBuffer` vacío; en la siguiente vuelta `writeToClient()` daba la respuesta por enviada y cerraba o reiniciaba el cliente antes de que el CGI respondiera. Con el socket sin eventos mientras dura el CGI ya no ocurre.
- **Escenario cubierto (pruebas `PRUEBA CGI SALIDA GRANDE` en `make test`):** salidas de 1 MiB y 1 MiB + 1 (límite memoria/fichero) y 20 MiB comparadas byte a byte; `Content-Length` de 3 MiB con el CGI vivo; 100 KB sin cabeceras; `HEAD` de 5 MiB con keep-alive; `Content-Length` > 1 GiB → 502; pipelining detrás de un CGI; 10 × 5 MiB en paralelo con memoria acotada (+8,5 MB frente a +80 MB antes del arreglo); cliente que corta a mitad sin dejar fds ni ficheros en `/tmp`. La salida infinita (tope de 1 GiB) se probó a mano pero no está en `make test`, porque ocuparía 1 GiB en `/tmp` (en algunas máquinas `tmpfs`, es decir RAM).
- **A tener en cuenta:**
  - Con el socket sin eventos, si el cliente se desconecta mientras corre su CGI no se detecta hasta intentar enviarle la respuesta (como mucho el timeout del CGI, 10 s); entonces se desconecta limpiamente.
  - No se hace streaming de la salida del CGI (`Transfer-Encoding: chunked`): el subject no lo exige y sería un rediseño. Queda como mejora opcional.
  - Siguen existiendo las copias del body de la petición `HTTPRequest::_body` → `CgiHandler::Request::body` → `_pendingBody` (acotadas por `client_max_body_size`).
  - `fcntl(F_SETFD, FD_CLOEXEC)` en los fds del fichero temporal: el subject solo nombra `F_SETFL`, `O_NONBLOCK` y `FD_CLOEXEC`; es la misma duda que en 1.4. Alternativa: `O_CLOEXEC` en el `open()`.
  - Relacionado y pendiente: las cabeceras de la **petición** no tienen tope (si nunca llega `\r\n\r\n`, `recvBuffer` crece). Se podría limitar con un `MAX_HEADER_SIZE` y responder 431/400.
- **Afecta:** `CgiHandler`, `Server`, `HTTPStatus`, `tests/e2e` (`fixtures.py`, `suites_cgi.py`, `run.py`).

### 2.2 Cabeceras hop-by-hop reenviadas desde CGI

- **Dónde:** `Server::buildCgiResponse()` (`srcs/server/Server.cpp:1559-1585`).
- **Qué pasa:** solo se filtran `Status` y `Content-Length`. Si el CGI emite `Connection`, `Transfer-Encoding`, `Keep-Alive`, `Upgrade`, `TE`, `Trailer` o `Location` inesperada, se reenvían aunque el servidor ya añade su propio `Content-Length` y decide el framing. Puede generar respuestas contradictorias o problemas de framing entre el servidor y clientes/proxies.
- **Propuesta:** filtrar cabeceras hop-by-hop controladas por el servidor y definir política para `Location`; impedir que el CGI imponga `Transfer-Encoding`/`Connection` en respuestas serializadas por el servidor. Verificar contra el subject antes de añadir reglas adicionales.
- **Afecta:** `Server::buildCgiResponse`.
- **Prioridad:** alta / seguridad HTTP.

### 2.3 Timeouts CGI y de cliente

- **Dónde:** `includes/cgi/CgiHandler.hpp:121` (`TIMEOUT_SECONDS = 10`), `Server::checkCgiTimeouts()` (`srcs/server/Server.cpp:1512-1542`), `Server::checkClientTimeouts()` (`srcs/server/Server.cpp:560-576`).
- **Qué pasa:**
  - El timeout CGI es fijo a 10 s. En pruebas de estrés con POST grandes y concurrencia puede matar CGIs legítimos (504).
  - `checkClientTimeouts()` no excluye clientes con CGI activo. Si un CGI tarda más de `CLIENT_TIMEOUT` (30 s), se desconecta al cliente y se limpia el CGI, aunque su timeout propio fuera mayor. Hoy 10 < 30 oculta el problema, pero la interacción es frágil.
  - El timeout expira llamando a `terminate()` que bloquea en `waitpid` (ver 1.1).
- **Propuesta:** decidir si el timeout CGI debe ser configurable o suficientemente alto; no aplicar timeout de cliente mientras haya CGI pendiente o posponerlo; hacer la terminación no bloqueante. El subject no fija un valor concreto, pero exige que el servidor no se cuelgue indefinidamente.
- **Afecta:** `CgiHandler`, `Server::checkCgiTimeouts`, `Server::checkClientTimeouts`.
- **Prioridad:** alta / integración.

### 2.4 `HEAD` y `DELETE` sobre recursos CGI

- **Dónde:** `Server::tryStartCgi()` (`srcs/server/Server.cpp:1234-1303`), `Server::processNextRequest()` (`srcs/server/Server.cpp:638`), `Server::prepareResponseForSending()` (`srcs/server/Server.cpp:1172-1193`).
- **Qué pasa:** `tryStartCgi()` no restringe el método: si una location tiene CGI y `allowed_methods` incluye `DELETE` o `HEAD`, un `DELETE` ejecuta el script en vez de seguir el flujo de borrado, y un `HEAD` ejecuta el CGI con `REQUEST_METHOD=HEAD`. Con `GET POST` (configuración normal de CGI) no ocurre, pero es una decisión implícita.
- **Estado actual de HEAD:** `isMethodAllowed()` solo permite HEAD si está declarado explícitamente en `allowed_methods`; en `prepareResponseForSending()` se elimina el body de HEAD conservando cabeceras, incluido `Content-Length`. No hay prueba específica de HEAD sobre CGI.
- **Propuesta:** decidir y documentar si solo `GET`/`POST` lanzan CGI; si se permite `HEAD` CGI, asegurar que el script se ejecute y que el body se descarte sin romper `Content-Length`; probar `DELETE` sobre una location CGI.
- **Afecta:** `Server::tryStartCgi`, configuración, pruebas.
- **Prioridad:** media / integración.

### 2.5 Detalles del entorno CGI: `PATH_INFO`, `CONTENT_LENGTH`, `HTTP_CONTENT_*`

- **Dónde:** `CgiHandler::buildEnv()` (`srcs/cgi/CgiHandler.cpp:287-373`), `Server::tryStartCgi()` (`srcs/server/Server.cpp:1277-1287`).
- **Qué pasa:**
  - **`PATH_INFO`:** actualmente se exporta como `scriptName + pathInfo` (la ruta completa del recurso), no como el sufijo posterior al script. El código lo documenta como necesario para el `cgi_tester` oficial.
  - **`CONTENT_LENGTH`:** solo se añade si el body no está vacío. Un `POST` con body vacío (`Content-Length: 0`) no lleva `CONTENT_LENGTH=0`.
  - **Duplicidad `HTTP_CONTENT_*`:** el bucle recorre todas las cabeceras y también emite `HTTP_CONTENT_LENGTH` y `HTTP_CONTENT_TYPE`, duplicando las variables especiales `CONTENT_LENGTH` y `CONTENT_TYPE`.
  - **`PATH_TRANSLATED`:** se compone `scriptPath + pathInfo`; conviene confirmar si es la traducción esperada por el subject/scripts.
  - **`SERVER_NAME`/`SERVER_PORT`:** se derivan de `Host`; en HTTP/1.0 sin `Host` quedan vacío/80.
- **Propuesta:**
  - Mantener `PATH_INFO` actual si el `cgi_tester` oficial lo exige, pero documentarlo y probar scripts que usen `PATH_INFO`; si se cambia a semántica CGI estricta, revalidar el tester oficial.
  - Exportar `CONTENT_LENGTH` (al menos `0`) cuando haya cabecera `Content-Length` o método con body.
  - Excluir `content-type`/`content-length` del bucle `HTTP_*` o justificar la duplicidad según el subject.
  - Comprobar `SERVER_NAME`/`SERVER_PORT` en peticiones sin `Host`.
- **Afecta:** `CgiHandler::buildEnv`, `Server::tryStartCgi`.
- **Prioridad:** media / depende del subject.

### 2.6 Escape por enlaces simbólicos

- **Dónde:** `Server::tryStartCgi()` (`srcs/server/Server.cpp:1261-1276`), `utils::normalizePath()` (`srcs/pathUtils.cpp`).
- **Qué pasa:** `normalizePath()` resuelve `.` y `..` y rechaza salir del root, pero no resuelve symlinks. Un enlace simbólico colocado dentro del root puede apuntar a un script fuera del root y `stat()`/`execve()` lo seguirán.
- **Restricción del subject:** la lista de funciones externas no incluye `fstat`, `lstat`, `realpath` ni `readlink`; `unlink`/`rmdir` tampoco. No se debe prometer una solución con funciones no permitidas. Verificar si alguna alternativa permitida (`open`/`access`/`stat`/`chdir`) permite mitigarlo sin romper el subject.
- **Propuesta:** documentarlo como limitación conocida o validar con el equipo/evaluador; no afirmar que la protección ante symlinks está resuelta.
- **Afecta:** `pathUtils`, `Server::tryStartCgi`.
- **Prioridad:** riesgo de seguridad / depende del subject.

### 2.7 Validación de salida CGI malformada y cabeceras con controles

- **Dónde:** `CgiHandler::splitOutput()` (`srcs/cgi/CgiHandler.cpp:391-432`), `HTTPResponse` (serialización) y `Server::buildCgiResponse()`.
- **Qué pasa:** además de los duplicados (1.7), `splitOutput()` no rechaza líneas sin `:`, no valida nombres/valores ni caracteres de control; una salida CGI malformada puede acabar como respuesta HTTP inválida en lugar de error controlado. `splitOutput()` devuelve `true` siempre y el llamador no comprueba nada.
- **Propuesta:** validar cabeceras CGI, retornar un estado de error y que `buildCgiResponse()` responda 500 (o descarte cabeceras inválidas) según la política elegida. Probar con CGI que devuelve cabeceras malformadas, valores con `\r`/controles y body sin cabeceras (este último caso debe seguir tratándose como body si el subject lo permite).
- **Afecta:** `CgiHandler::splitOutput`, `Server::buildCgiResponse`.
- **Prioridad:** alta / robustez.

---

## 3. Problemas de integración

1. **`finishCgi`/`failCgi`/`checkCgiTimeouts` y páginas de error configuradas:** ya descrito en 1.9. Hay que decidir dónde guardar la configuración efectiva mientras el CGI está activo sin acoplar `CgiHandler` a `Config`.
2. **`HTTPResponse` y cabeceras múltiples:** cambiar la representación de cabeceras afecta a todos los constructores de respuestas (`Server`, CGI, errores, redirects, autoindex) y a `serialize()`/`serializeWithoutBody()`. No cambiar sin justificar, pero para `Set-Cookie` actualmente hay una limitación real.
3. **Pipelining y buffer de recepción durante CGI:** `readFromClient()` sigue leyendo y acumulando en `recvBuffer` mientras hay CGI activo para evitar busy loop con `POLLIN`. Mantiene el orden y no procesa la segunda petición hasta terminar la primera, pero no hay límite de acumulación (2.1). Definir si se debe dejar de leer temporalmente, limitar o cerrar.
4. **Timeout de cliente vs CGI:** descrito en 2.3; la gestión de timeouts está separada entre `checkClientTimeouts()` y `checkCgiTimeouts()` y comparten cliente/fd sin coordinación explícita.
5. **Salida CGI con `Content-Length`:** la condición de fin de lectura está acoplada únicamente a EOF en `CgiHandler`; el subject menciona `content_length` de la salida. Conviene desacoplar “lectura completa” y “proceso recogido”.
6. **Despacho de métodos a CGI:** `tryStartCgi` se llama antes de `handleRequest` para cualquier método permitido; revisar `HEAD`/`DELETE` (2.4).
7. **`Content-Type` duplicado / `HTTP_CONTENT_*`:** el parser de peticiones normaliza y combina cabeceras duplicadas, pero el entorno CGI debe tener su propia política; no reutilizar `handleDuplicateHeader()` sin analizar `Set-Cookie` y cabeceras de respuesta.
8. **Dependencias de fds heredados:** `Server` crea sockets en `ServerSocket` y ficheros en `Client`; si se decide `FD_CLOEXEC`, hay que aplicarlo en todos los puntos de creación y revisar `dup2()`/pipes.

---

## 4. Mejoras recomendables

- **Buffers de lectura CGI:** `CgiHandler::readFromStdout()` usa `char buffer[4096]`; usar un bloque mayor reduce syscalls y mejora throughput sin cambiar la lógica.
- **Liberar memoria antes:** tras enviar todo el body al stdin se puede liberar `_pendingBody` (hoy se conserva hasta destruir el handler); evitar copias del body en `tryStartCgi`/`buildCgiResponse`.
- **`envToArgv()`:** reserva memoria con `new` sin comprobar `NULL`; en el hijo se libera al hacer `execve`/`_exit`, pero se puede documentar/considerar asignación en el padre o comprobar. (No es fuga del proceso servidor).
- **`stderr` del CGI:** hereda el stderr del servidor; podría saturar/mezclar logs. Valorar redirigir a `/dev/null` o a un destino controlado si el subject lo permite.
- **Error de `execve()` y estado de salida:** hoy la única señal es “salida vacía → 500”. Si el script imprime algo y luego falla, se responde como éxito; si se quiere distinguir, usar el estado de `waitpid` (sin bloquear) y decidir política (cuidado con scripts que devuelven códigos no nulos tras responder).
- **Tests de regresión:** añadir a `make test`/manuales: CGI que cierra stdout y sigue vivo (waitpid), CGI que cierra stdin antes de leer todo, CGI con `Content-Length` y sin cerrar stdout, dos `Set-Cookie`, cabeceras CGI duplicadas/malformadas, `Status` inválido (`404abc`, `999`, `40`), `Content-Type` duplicado, `Connection`/`Transfer-Encoding` emitidos por CGI, salida CGI enorme, CGI lento + timeout de cliente, pipelining detrás de CGI, `HEAD` CGI y `DELETE` sobre location CGI.
- **Revisar función `getCgiByFd()`:** recorre todo el mapa por cada fd de `poll()`; no es un bug, pero con muchos CGIs podría ser coste O(n); un mapa fd→cliente lo haría O(1).

---

## 5. Aspectos correctos / que conviene mantener

- Separación conceptual: `CgiHandler` no depende de `Config`/`HTTPRequest`; `Server` transforma la salida en `HTTPResponse`.
- `tryStartCgi()` resuelve location/`EffectiveConfig`, comprueba extensión, `stat()` de fichero regular y normaliza con `pathUtils::normalizePath()` (bloqueo de `..` fuera del root).
- Métodos no permitidos devuelven 405 con cabecera `Allow` (fuera de CGI).
- `closed pipe`/desconexión: `disconnectClient()` llama a `cleanupCgi()`; `cleanupCgi` quita fds del `poll()` y `delete` del handler ejecuta `terminate()`.
- `writeToStdin()` controla escrituras parciales con `_bodyBytesSent` y cierra stdin cuando termina el body o si está vacío al arrancar.
- `readFromStdout()` acumula lecturas; `Server::handleCgiEvent()` llama a `readFromStdout()` también ante `POLLIN | POLLHUP` para drenar stdout antes de EOF.
- `buildCgiResponse()` recalcula `Content-Length` con el body real y no confía en el del CGI; `splitOutput()` soporta `\r\n\r\n` y `\n\n`.
- `Server::runLoop()` evita procesar una segunda petición mientras el CGI sigue activo y conserva el orden; las peticiones pipelined quedan en `recvBuffer` y se procesan al resetear el cliente en `writeToClient()`.
- `CgiHandler::start()` limpia los pipes si fallan `pipe()`/`fork()`; `terminate()` es idempotente en el caso normal (salvo los problemas de `waitpid`/`kill` descritos).
- `CgiHandler` ya des-chunkea el body antes de enviarlo al CGI (el parser HTTP lo entrega normalizado) y ejecuta el script en su directorio con `chdir(scriptDir)`.
- `HTTPRequestParser` ya tiene política de duplicados para peticiones HTTP (distinta de la salida CGI; no se debe reutilizar sin más).

---

## 6. Contraste con el subject (`Webserv.pdf`, 09.2026)

1. **Funciones externas permitidas:** `fcntl` está en la lista; la nota de macOS permite `F_SETFL`, `O_NONBLOCK` y `FD_CLOEXEC` (no otros flags). `fstat` **no** está permitido; `unlink`/`rmdir` tampoco aparecen; `lstat`/`realpath`/`readlink` no están en la lista. Por tanto:
   - La propuesta de `FD_CLOEXEC` es compatible en principio, verificando la restricción de flags según plataforma.
   - No proponer `fstat`, `unlink`, `rmdir`, `realpath` ni `lstat` como solución obligatoria.
   - **Ojo adicional (fuera del alcance CGI):** el código usa funciones como `getpeername`, `inet_ntoa`, `time`, `difftime`, `remove` o `getenv` (debug) que no figuran en la lista del subject; conviene que el equipo verifique si el evaluador considera que las funciones de la biblioteca estándar quedan fuera de esa lista o si solo se aplica a syscalls. No es un fallo de CGI, pero es un riesgo de cumplimiento del subject.
2. **CGI y `PATH_INFO`:** el subject exige que *“the full request and arguments provided by the client must be available to the CGI”*; no fija que `PATH_INFO` sea solo el sufijo posterior al script. El `cgi_tester` oficial exige que `PATH_INFO` exista y coincida con la ruta de `REQUEST_URI` (sin query), por lo que el comportamiento actual (`PATH_INFO` = ruta completa) es coherente con la evaluación oficial; documentarlo y no cambiarlo a la semántica CGI estricta sin revalidar el tester.
3. **Salida CGI y `Content-Length`:** el subject dice: *“If no content_length is returned from the CGI, EOF will mark the end of the returned data.”* Esto respalda revisar 1.10: si el CGI sí devuelve `Content-Length`, el servidor puede completar la lectura con esa longitud sin esperar necesariamente EOF; si no, EOF marca el final.
4. **Ejecución en directorio correcto:** cumplido (`chdir(scriptDir)`); mantenerlo.
5. **Des-chunking del body CGI:** cumplido por el parser HTTP antes de `tryStartCgi`; mantener.
6. **Respuesta HTTP:** el servidor debe construir el framing y no fiarse del `Content-Length` CGI; actualmente se recalcula (correcto). Revisar en cambio las cabeceras hop-by-hop reenviadas (2.2).
7. **Páginas de error:** el subject exige páginas de error por defecto si no se proporcionan; el servidor las tiene. Los errores CGI deberían ser coherentes con las `error_page` configuradas (1.9).
8. **No bloquear / `poll()` / `errno`:** las mejoras propuestas deben mantener una única `poll()` principal, pipes no bloqueantes, I/O solo tras eventos de `poll()` y no usar `errno` para decidir flujo tras `read/write/recv/send`. Los cambios de `waitpid`/`kill`/`fcntl` son compatibles con funciones permitidas (`waitpid`, `kill`, `signal`, `fcntl`, `close`).
9. **Timeout CGI:** el subject no manda un valor fijo; debe evitar cuelgues indefinidos. Valorar subir/hacer configurable el timeout si los CGIs legítimos o el stress lo necesitan, sin bloquear el bucle.
10. **Bonuses:** el subject propone cookies/sesión y múltiples tipos de CGI. El servidor soporta varios intérpretes por location (Python, shell, `cgi_tester` en nuestras pruebas), pero las múltiples `Set-Cookie` están limitadas por `HTTPResponse` (1.7); las sesiones dependen del CGI y no hay almacén de sesiones propio en el servidor.
11. **README en inglés:** el subject exige que `README.md` esté en inglés; la sección `### Pruebas automáticas` añadida en español debería pasarse a inglés antes de la evaluación (observación adicional detectada al revisar el PDF, no relacionada con CGI).

---

## 7. Orden de implementación propuesto

### Fase 1 — Bugs y bloqueos (imprescindible)
1. `waitpid()` no bloqueante (`WNOHANG`/`EINTR`), separar EOF de recogida, comprobar `kill()` y estado de salida.
2. `setupParent()` con `F_GETFL`/`F_SETFL` y comprobación de errores; `start()` debe limpiar y fallar coherentemente.
3. Comprobar `dup2()` en `runChild()`; `SIGPIPE` a `SIG_DFL` en el hijo.
4. Cerrar stdin y retirar del `poll()` ante `POLLHUP`/`POLLERR`; evitar bucles de escritura sin progreso.
5. `FD_CLOEXEC` en descriptores del servidor y no heredar fds innecesarios.

### Fase 2 — Corrección HTTP/CGI
1. `splitOutput()`/`buildCgiResponse()`: validación y normalización de cabeceras, duplicados y `Set-Cookie` múltiples (impacto en `HTTPResponse`).
2. `Status:` estricto y coherencia con `HTTPStatus`.
3. Filtrar cabeceras hop-by-hop y revisar `Location`.
4. Errores CGI con `createErrorResponse()` y `error_page`.
5. Terminar lectura con `Content-Length` CGI si procede, manteniendo recogida no bloqueante del hijo.

### Fase 3 — Entorno, límites y política
1. `CONTENT_LENGTH=0`, revisar duplicidad `HTTP_CONTENT_*`, `PATH_INFO` según `cgi_tester`, `SERVER_NAME`/`SERVER_PORT` sin `Host`.
2. Intérprete relativo: resolver antes del `chdir()` o exigir absoluto.
3. Límite de salida CGI y de `recvBuffer` pendiente; liberar `_pendingBody`; reducir copias.
4. Coordinar timeout CGI con `checkClientTimeouts()`; revisar `HEAD`/`DELETE` sobre CGI y `error_page`.
5. Documentar protección de symlinks como limitación/dependencia del subject.

### Fase 4 — Pruebas de regresión
Añadir a `make test` o pruebas manuales los casos de la sección 4 y los del punto 15 de `preguntitas.md`: CGI que cierra stdout y sigue vivo, cierre temprano de stdin, salida con `Content-Length` sin cerrar stdout, cookies múltiples, cabeceras duplicadas/malformadas, `Status` inválido, `Connection`/`Transfer-Encoding` desde CGI, salida muy grande, timeout + siguiente petición keep-alive, pipelining tras CGI, `HEAD` CGI y `DELETE` sobre location CGI.
