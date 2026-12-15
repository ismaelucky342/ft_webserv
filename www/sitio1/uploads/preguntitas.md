# Revisión técnica de la integración CGI en el proyecto webserv (42)

## 1. Objetivo de la revisión

Quiero que revises en profundidad la integración CGI que ha desarrollado un compañero y que estamos incorporando a nuestro servidor web.

El objetivo principal NO es comprobar únicamente que el CGI funcione de manera aislada, sino verificar que está correctamente integrado con la arquitectura existente del servidor, que respeta el comportamiento HTTP, que no introduce bloqueos ni fugas de recursos y que no rompe funcionalidades que ya teníamos implementadas.

**No queremos reescribir el proyecto ni aceptar cambios por el mero hecho de que sean mejoras teóricas.** Queremos identificar problemas reales, valorar su importancia y proponer modificaciones justificadas y compatibles con nuestro proyecto.

Antes de proponer código, analiza responsabilidades, flujo de ejecución y relaciones entre clases.

## 2. Restricciones del proyecto

- C++98 exclusivamente.
- Compilación con `-Wall -Werror -Wextra -std=c++98`.
- Sin librerías externas ni Boost.
- Hay una lista de funciones permitidas por el subject que debe respetarse estrictamente. Entre las funciones que conocemos están `execve`, `pipe`, `stat`, `open`, `opendir`, `readdir` y `closedir`.
- `fstat` no está permitido.
- Tampoco debemos asumir que podemos utilizar `unlink` o `rmdir`.
- El servidor utiliza `poll()` para gestionar múltiples conexiones y descriptores sin bloquear el bucle principal.
- Hay que respetar el subject de 42 por encima de recomendaciones genéricas de implementación.

## 3. Arquitectura existente del servidor

La clase `Server` gestiona:

- Los sockets de escucha.
- Los descriptores registrados en `_pollFds`.
- Los clientes, almacenados en `_clients` (`map<int, Client>`).
- El parser HTTP.
- Los procesos CGI mediante `_cgiHandlers`.

El servidor utiliza `poll()` con un timeout de 1000 ms.

La clase `Client` mantiene, entre otras cosas:

- `recvBuffer`: datos recibidos del cliente.
- `sendBuffer`: datos pendientes de enviar.
- `bytesSent`: control de escrituras parciales.
- Estado de keep-alive.
- Última actividad.
- Información para enviar archivos grandes por bloques.

La gestión de peticiones HTTP ya estaba implementada antes de integrar CGI. Incluye GET, POST convencional y DELETE, además de validación de cabeceras, body, rutas, virtual hosts y métodos permitidos.

La configuración se resuelve mediante `EffectiveConfig`, que centraliza los valores efectivos de la configuración, incluyendo root, location, métodos permitidos y parámetros relacionados.

Es importante mantener la separación entre:

- Parseo HTTP.
- Resolución de configuración.
- Tratamiento normal de peticiones.
- Ejecución CGI.
- Construcción de respuestas HTTP.

## 4. Flujo de integración CGI actual

La integración sigue esta estructura:

1. `runLoop()` detecta eventos de `poll()`.
2. Si el descriptor pertenece a un CGI, se delega en `handleCgiEvent()`.
3. Si es un cliente, se procesa normalmente.
4. `readFromClient()` recibe datos y los almacena en `recvBuffer`.
5. `processNextRequest()` analiza una petición HTTP completa.
6. Una vez validada y construida la petición, se intenta ejecutar `tryStartCgi()`.
7. Si la petición corresponde a un CGI, se inicia el proceso y se devuelve sin ejecutar `handleRequest()`.
8. Si no corresponde a CGI, continúa el tratamiento HTTP normal.
9. El servidor escribe el body de la petición en el stdin del CGI y lee su stdout mediante `poll()`.
10. Cuando termina el CGI, `buildCgiResponse()` transforma su salida en una `HTTPResponse`.
11. La respuesta se envía al cliente mediante el mecanismo habitual de `writeToClient()`.

Esta separación parece correcta conceptualmente: `CgiHandler` ejecuta y recoge la salida del programa externo, mientras que `Server` sigue siendo responsable de HTTP.

## 5. Aspectos de integración que deben revisarse

### 5.1. Gestión de peticiones pendientes durante un CGI

Actualmente, si un cliente tiene un CGI activo, `readFromClient()` continúa acumulando datos en `recvBuffer`, pero no procesa otra petición.

Esto evita procesar peticiones posteriores antes de terminar la primera y mantiene el orden de las respuestas.

En `writeToClient()`, cuando termina de enviarse la respuesta CGI, se ejecuta:

```cpp
client.reset();
if (!processNextRequest(clientSocket))
    setPollEvent(clientSocket, POLLIN);
```

Esto permite procesar inmediatamente las peticiones que ya estuvieran acumuladas en `recvBuffer`, sin esperar a recibir nuevos datos.

**Comprobar:**

- Que el orden de las respuestas se mantiene.
- Que no se procesa una segunda petición mientras la primera sigue ejecutándose.
- Que las peticiones pipelined siguen funcionando.
- Que no se acumula indefinidamente información en `recvBuffer` mientras un CGI está activo.
- Que existen límites razonables para los datos pendientes.

### 5.2. Gestión de descriptores y eventos de poll()

`runLoop()` guarda el tamaño de `_pollFds` antes de llamar a `poll()` y copia cada `pollfd` antes de procesarlo, para evitar problemas si el vector cambia durante la iteración.

El despacho de eventos CGI se realiza antes de algunas comprobaciones generales de errores de descriptor.

**Comprobar:**

- Que `POLLNVAL` se gestiona correctamente también para descriptores CGI.
- Que no se utilizan descriptores después de cerrarlos.
- Que los descriptores eliminados no siguen registrados en `_pollFds`.
- Que no se procesan eventos de descriptores que ya hayan sido eliminados durante la misma iteración.
- Que los cambios de `_pollFds` durante el bucle no provocan comportamientos inesperados.
- Que `POLLHUP`, `POLLERR` y `POLLIN` se combinan correctamente.

Hay un posible problema concreto en `handleCgiEvent()`:

Para stdin CGI, actualmente se llama a `writeToStdin()` cuando aparecen `POLLOUT`, `POLLHUP` o `POLLERR`.

Hay que revisar si ante `POLLHUP` o `POLLERR` debería cerrarse el extremo de escritura y retirarse de `poll()` en lugar de intentar seguir escribiendo.

Para stdout, hay que comprobar que se siguen leyendo los datos pendientes cuando aparecen `POLLIN` junto con `POLLHUP`.

### 5.3. Escrituras y lecturas parciales

El CGI utiliza pipes no bloqueantes.

`writeToStdin()` controla las escrituras parciales mediante:

- `_pendingBody`
- `_bodyBytesSent`

`readFromStdout()` acumula los datos recibidos en `_rawOutput`.

Comprobar:

- Que las escrituras parciales no pierden ni duplican datos.
- Que el stdin se cierra cuando se ha enviado todo el body.
- Que un body vacío provoca el cierre correcto del stdin.
- Que el servidor nunca espera bloqueado a que el CGI consuma datos.
- Que las lecturas parciales de stdout se acumulan correctamente.
- Que la detección de EOF es correcta.
- Que no hay pérdida de datos si llegan eventos `POLLIN` y `POLLHUP` simultáneamente.
- Que hay límites razonables para el tamaño de la salida CGI, porque actualmente `_rawOutput` crece sin un límite aparente.

### 5.4. SIGPIPE

El servidor ignora `SIGPIPE` en `setupSignals()`:

```cpp
signal(SIGPIPE, SIG_IGN);
```

Esto evita que el servidor termine si intenta escribir en un pipe cuyo lector ha cerrado el extremo correspondiente.

Sin embargo, el proceso hijo CGI hereda esa disposición de señal y, al ejecutar `execve()`, puede seguir teniendo `SIGPIPE` ignorada.

Valorar si conviene restaurar `SIGPIPE` a su comportamiento por defecto en el hijo antes de ejecutar el intérprete CGI.

No modificar el tratamiento global de señales del servidor sin justificarlo.

### 5.5. Bloqueos al esperar procesos

Actualmente `reapChild()` utiliza:

```cpp
waitpid(_pid, &status, 0);
```

Esto espera al proceso de forma bloqueante.

Además, `readFromStdout()` llama a `reapChild()` cuando detecta EOF.

Hay que analizar un caso importante: el CGI puede cerrar stdout y continuar ejecutándose. En ese escenario, el servidor podría bloquearse esperando a que termine el proceso.

También se utiliza `reapChild()` desde `terminate()`, que se ejecuta al cancelar procesos o destruir el handler.

**Comprobar:**

- Si `waitpid()` puede bloquear el bucle principal.
- Si debe utilizarse `WNOHANG` en las rutas normales.
- Cómo gestionar `EINTR` sin perder el PID.
- Cómo evitar procesos zombie.
- Cómo garantizar la limpieza de procesos al cerrar el servidor.
- Si la finalización del proceso y la recepción del EOF deben tratarse como dos condiciones independientes.

### 5.6. Timeout CGI

El timeout actual es de 10 segundos:

```cpp
static const int TIMEOUT_SECONDS = 10;
```

`checkTimeout()` comprueba el tiempo transcurrido y, si se supera, ejecuta `terminate()` y cambia el estado a `TIMED_OUT`.

`Server::checkCgiTimeouts()` elimina el handler, sus descriptores y genera una respuesta de error.

Comprobar:

- Que el timeout no bloquea el bucle principal.
- Que el proceso se termina realmente.
- Que no quedan descriptores registrados en `poll()`.
- Que no quedan procesos zombie.
- Que el cliente recibe un error HTTP apropiado.
- Que se respeta el keep-alive y el estado de conexión.
- Si el timeout debe ser configurable o si el valor fijo es suficiente para el subject.

### 5.7. Limpieza de recursos y ownership

`Server` mantiene los `CgiHandler` mediante punteros y es responsable de eliminarlos.

`cleanupCgi(clientFd)`:

- Obtiene los descriptores del handler.
- Los elimina de `poll()`.
- Ejecuta `delete`.
- Elimina la entrada del mapa.

El destructor de `Server` también elimina los handlers CGI.

El destructor de `CgiHandler` llama a `terminate()`.

Comprobar:

- Que cada descriptor se cierra exactamente una vez.
- Que no hay dobles cierres.
- Que no hay fugas de descriptores en fallos parciales de `start()`.
- Que no hay procesos huérfanos.
- Que `terminate()` es idempotente.
- Que la propiedad de cada descriptor y cada proceso está bien definida.
- Que si falla el registro de un descriptor en `_pollFds`, se limpian correctamente los recursos ya creados.
- Que no hay accesos a `Client` después de que este haya sido eliminado.

### 5.8. Herencia de descriptores por el proceso hijo

En `runChild()` se redirigen stdin y stdout mediante `dup2()` y después se cierran los cuatro extremos originales de los pipes.

Pero el proceso hijo puede heredar otros descriptores abiertos por el servidor, como sockets de escucha, conexiones de clientes, archivos u otros pipes CGI.

Esto puede provocar que el programa CGI mantenga abiertos descriptores que no necesita.

Comprobar:

- Qué descriptores hereda el hijo.
- Si existe una estrategia compatible con el subject para evitar esa herencia.
- Si se puede utilizar `FD_CLOEXEC` de forma adecuada.
- Si los descriptores del servidor deben marcarse como close-on-exec.
- Si el comportamiento de `dup2()` y los descriptores redirigidos es correcto.

También hay que comprobar los valores de retorno de `dup2()`, `chdir()` y las operaciones críticas del hijo.

### 5.9. Directorio de trabajo e intérprete

En `runChild()` se hace `chdir(scriptDir)` y se ejecuta el intérprete CGI.

El intérprete puede configurarse mediante `interpreterPath`.

Comprobar un posible problema: si `interpreterPath` es relativo, después de hacer `chdir(scriptDir)` puede apuntar a una ubicación distinta de la esperada.

Valorar si debe exigirse una ruta absoluta o resolverse previamente.

También comprobar cómo se construyen:

- `scriptPath`
- `scriptName`
- `pathInfo`
- `argv`
- `execPath`

Y si se corresponden con el comportamiento esperado por CGI.

## 6. Validación de la petición y selección del CGI

`tryStartCgi()`:

1. Busca el `Location`.
2. Obtiene `EffectiveConfig`.
3. Comprueba si hay una extensión CGI configurada.
4. Comprueba si el método está permitido.
5. Comprueba la extensión del recurso.
6. Construye la ruta del script y el `PATH_INFO`.
7. Normaliza la ruta.
8. Comprueba el archivo con `stat()`.
9. Verifica que es un archivo regular.
10. Construye `CgiHandler::Request`.
11. Inicia el proceso y registra los pipes en `poll()`.

La integración con `EffectiveConfig`, `normalizePath()` e `isMethodAllowed()` parece correcta conceptualmente.

Comprobar:

- Que solo se ejecutan scripts dentro del root configurado.
- Que la normalización de rutas impide traversal mediante `..`.
- Que se trata correctamente la extensión CGI.
- Que se distingue entre script inexistente, sin permisos y otros errores.
- Que un directorio no puede ejecutarse como script.
- Que los métodos no permitidos devuelven 405 y una cabecera `Allow` adecuada.
- Que las peticiones GET y POST pueden ejecutar CGI si están configuradas.
- Que el POST CGI recibe el body correcto.
- Que DELETE no se desvía accidentalmente hacia CGI si no corresponde.
- Que el comportamiento de `PATH_INFO` y query string es correcto.
- Que no se confunden rutas del sistema de archivos con rutas URL.

La protección frente a escapes mediante enlaces simbólicos es una cuestión pendiente en el proyecto. No se debe afirmar que está resuelta si las funciones permitidas no permiten implementarla.

## 7. Construcción de variables de entorno CGI

`CgiHandler::Request` contiene:

- `method`
- `scriptPath`
- `scriptName`
- `pathInfo`
- `queryString`
- `serverProtocol`
- `remoteAddr`
- `contentType`
- `body`
- `headers`

`buildEnv()` construye el entorno que recibe el proceso mediante `execve()`.

Hay que revisar en profundidad:

- `REQUEST_METHOD`
- `SCRIPT_FILENAME`
- `SCRIPT_NAME`
- `PATH_INFO`
- `QUERY_STRING`
- `SERVER_PROTOCOL`
- `REMOTE_ADDR`
- `CONTENT_TYPE`
- `CONTENT_LENGTH`
- `GATEWAY_INTERFACE`
- `SERVER_SOFTWARE`
- Variables `HTTP_*` derivadas de las cabeceras de petición.

Comprobar:

- Que los nombres de las variables son correctos.
- Que `CONTENT_LENGTH` corresponde al body real enviado al CGI.
- Que `CONTENT_TYPE` se trata correctamente cuando no existe.
- Que las cabeceras se transforman correctamente a variables `HTTP_*`.
- Que no se duplican variables.
- Que los valores no pueden inyectar entradas adicionales en el entorno.
- Que se respetan las reglas de CGI y el subject.
- Que `envToArgv()` construye correctamente el array terminado en NULL.
- Que no hay problemas de memoria o punteros inválidos.

Especial atención a `HTTP_COOKIE`, `HTTP_CONTENT_TYPE` y `HTTP_CONTENT_LENGTH`: revisar si se están tratando conforme a las reglas CGI y no duplicando variables especiales.

## 8. Interpretación de la salida CGI

`buildCgiResponse()` recibe la salida del handler y construye una `HTTPResponse`.

El funcionamiento actual es:

1. `splitOutput()` separa cabeceras CGI y body.
2. Se recorren las cabeceras.
3. Si aparece `Status`, se utiliza para establecer el código HTTP.
4. Se ignora `Content-Length` generado por el CGI.
5. Se recalcula `Content-Length` a partir del body real.
6. Si no hay `Content-Type`, se añade `text/html`.
7. Se establece el status y el body.

La idea general es correcta: el servidor debe ser responsable de construir la respuesta HTTP final, no el CGI.

### 8.1. Cabecera Status

Actualmente se utiliza un `istringstream` para extraer el código numérico de `Status`.

Comprobar que se rechazan valores incorrectos como:

- `404abc`
- `40`
- `999`
- Texto sin código.
- Valores que no estén soportados por `HTTPStatus`.

No basta con que el número esté entre 100 y 599 si `getStatusMessage()` no tiene una correspondencia válida para ese código.

Hay que revisar la definición completa de `HTTPStatus` y `getStatusMessage()`.

### 8.2. Content-Length

El servidor recalcula `Content-Length` con el tamaño real del body.

Esto debe mantenerse: no debemos confiar en el valor que envíe el CGI.

Comprobar que:

- Se elimina cualquier `Content-Length` proporcionado por el CGI.
- El valor generado corresponde exactamente al body enviado.
- No se genera una longitud incorrecta cuando el CGI no devuelve body.
- Se respeta el comportamiento especial de métodos HTTP como HEAD.

### 8.3. Cabeceras hop-by-hop y controladas por el servidor

Actualmente `buildCgiResponse()` reenvía prácticamente todas las cabeceras recibidas del CGI, excepto `Status` y `Content-Length`.

Revisar si deben filtrarse también cabeceras que el servidor debe controlar, especialmente:

- `Connection`
- `Transfer-Encoding`
- `Keep-Alive`
- Otras cabeceras hop-by-hop.

No se debe permitir que la salida CGI contradiga el framing HTTP que construye el servidor.

También revisar el tratamiento de `Location`, porque CGI tiene reglas especiales para redirecciones.

No implementar comportamientos adicionales sin comprobar antes qué exige el subject.

## 9. Problema detectado: cabeceras duplicadas

Este punto merece especial atención porque ya tenemos una solución implementada en el parser HTTP de peticiones.

En `HTTPRequestParser` tenemos:

```cpp
void HTTPRequestParser::handleDuplicateHeader(
    HTTPRequest &request,
    const std::string &key,
    std::string &value)
{
    std::string lowerKey = stringUtils::toLowerString(key);

    if (request.hasHeader(lowerKey))
    {
        if (lowerKey == "host" ||
            lowerKey == "content-length" ||
            lowerKey == "transfer-encoding")
            throw HTTPException(BAD_REQUEST, true);

        std::string separator =
            (lowerKey == "cookie") ? "; " : ", ";

        value = request.getHeader(lowerKey) + separator + value;
    }
}
```

Esta función trata las cabeceras repetidas en las peticiones HTTP:

- Normaliza los nombres a minúsculas.
- Combina cabeceras repetibles con coma y espacio.
- Utiliza `; ` para Cookie.
- Rechaza duplicados de Host, Content-Length y Transfer-Encoding.

La salida CGI necesita su propio tratamiento de cabeceras duplicadas.

Actualmente `splitOutput()` utiliza:

```cpp
headers[key] = value;
```

Esto sobrescribe silenciosamente una cabecera anterior si aparece otra con el mismo nombre.

Además, `std::map` distingue mayúsculas y minúsculas, por lo que:

```http
Content-Type: text/html
content-type: application/json
```

pueden almacenarse como dos entradas diferentes.

Hay que revisar:

- Normalización de nombres a minúsculas.
- Detección de duplicados.
- Reglas de combinación según el tipo de cabecera.
- Cabeceras que no admiten duplicados o cuya repetición requiere tratamiento especial.
- Qué hacer con cabeceras malformadas.
- Si se debe rechazar una salida CGI incorrecta o tolerarla según lo que permita el subject.

**Importante:** no reutilizar automáticamente las reglas del parser HTTP de peticiones. La salida CGI tiene sus propias particularidades.

Por ejemplo, `Set-Cookie` no debe combinarse mediante comas: cada cookie debe conservarse como una cabecera independiente.

Esto nos lleva al siguiente problema.

## 10. Limitación actual de HTTPResponse

La clase `HTTPResponse` almacena las cabeceras así:

```cpp
std::map<std::string, std::string> _headers;
```

Y su método:

```cpp
void HTTPResponse::setHeader(
    const std::string &key,
    const std::string &value)
{
    _headers[stringUtils::toLowerString(key)] = value;
}
```

La serialización recorre el mapa y genera las cabeceras HTTP.

Esta implementación tiene ventajas:

- Normaliza los nombres a minúsculas.
- Evita duplicados accidentales.
- Permite buscar y sobrescribir cabeceras fácilmente.

Pero también tiene una limitación: no permite representar varias cabeceras con el mismo nombre.

Esto es especialmente importante para `Set-Cookie`, donde varias cabeceras son válidas y no se deben concatenar con comas.

Revisar si el almacenamiento actual es suficiente para el proyecto o si conviene cambiar la representación de las cabeceras de respuesta.

Si se propone modificarlo, analizar el impacto en todas las partes del servidor que utilizan `HTTPResponse`, no solo en CGI.

No cambiarlo sin justificar por qué es necesario.

## 11. Parser de salida CGI: splitOutput()

La función actual busca primero el separador `\r\n\r\n` y, si no lo encuentra, busca `\n\n`.

Después separa el bloque de cabeceras del body.

Si no encuentra separador, considera que toda la salida es body y devuelve cabeceras vacías.

Esto se ha planteado como comportamiento permisivo porque el subject permite tratar la salida sin cabeceras como body.

Revisar:

- Que ambos separadores se detectan correctamente.
- Que no se pierde ningún byte del body.
- Que se eliminan correctamente los `\r` finales de cada línea.
- Que los nombres y valores se separan por el primer `:`.
- Que se eliminan espacios y tabuladores sobrantes.
- Que se normalizan los nombres.
- Que se detectan cabeceras vacías o malformadas.
- Que se trata correctamente una salida sin cabeceras.
- Que no se confunde una salida malformada con una salida válida.
- Que los duplicados se gestionan correctamente.

Actualmente las líneas sin `:` se ignoran y la función devuelve `true` prácticamente siempre.

Valorar si esta tolerancia es adecuada o si debe distinguirse entre salida sin cabeceras y cabeceras malformadas.

## 12. Compatibilidad con HEAD

El servidor ya está revisando la incorporación del método HEAD.

Hay que analizar cómo debe comportarse HEAD cuando el recurso se ejecuta mediante CGI.

La respuesta debe tener el mismo comportamiento de cabeceras que la respuesta GET equivalente, pero sin enviar el body al cliente.

Comprobar:

- Si HEAD está permitido por la configuración.
- Si debe ejecutarse el CGI para obtener las cabeceras reales.
- Si se debe descartar el body después de ejecutar el CGI.
- Si `Content-Length` debe reflejar el tamaño que habría tenido el body de GET.
- Cómo se integra esto con `writeToClient()` y el mecanismo de envío habitual.

No asumir que basta con eliminar el body sin estudiar cómo se genera la respuesta CGI.

## 13. Errores HTTP y páginas de error configuradas

El servidor ya dispone de `createErrorResponse()` para construir respuestas de error y utilizar páginas personalizadas configuradas mediante `error_page`.

Sin embargo, algunos caminos de error CGI utilizan `createDefaultErrorPage()`.

Esto provoca una inconsistencia: los errores normales pueden respetar las páginas configuradas y los errores CGI pueden no hacerlo.

Revisar:

- `finishCgi()`
- `failCgi()`
- `checkCgiTimeouts()`
- Errores al iniciar el proceso.
- Errores de ejecución.
- Salida CGI vacía.
- Timeout CGI.

Valorar cómo recuperar la configuración efectiva del cliente para construir los errores mediante el mecanismo habitual del servidor.

No acoplar `CgiHandler` a `Config`: el handler debería seguir siendo independiente de HTTP y de la configuración del servidor.

También comprobar si los errores CGI deben cerrar la conexión o si puede mantenerse keep-alive.

## 14. Archivos y clases que deben revisarse conjuntamente

La revisión no debe limitarse a `CgiHandler`.

Analizar las interacciones entre:

- `Server.hpp` / `Server.cpp`
- `Client.hpp` / `Client.cpp`
- `CgiHandler.hpp` / `CgiHandler.cpp`
- `HTTPRequest.hpp`
- `HTTPRequestParser.hpp` / `HTTPRequestParser.cpp`
- `HTTPResponse.hpp` / `HTTPResponse.cpp`
- `HTTPException.hpp`
- `HTTPStatus.hpp` / implementación de `getStatusMessage()`
- `EffectiveConfig`
- `Config`, `Location` y resolución de configuración.
- Funciones de normalización de rutas.
- Funciones de gestión de `poll()`.

## 15. Pruebas que deben contemplarse

Como mínimo, revisar o proponer pruebas para estos casos:

### Ejecución básica

- GET a un script CGI.
- POST a un script CGI.
- CGI con body vacío.
- CGI con body grande.
- CGI con query string.
- CGI con PATH_INFO.
- CGI que devuelve cabeceras y body.
- CGI que devuelve solo body.
- CGI que devuelve una respuesta de error mediante Status.
- CGI que devuelve una redirección mediante Location.

### Errores

- Script inexistente.
- Ruta que apunta a un directorio.
- Falta de permisos.
- Intérprete inexistente.
- Fallo de `execve()`.
- CGI que no devuelve nada.
- CGI que devuelve cabeceras malformadas.
- CGI que supera el timeout.
- CGI que termina antes de consumir el body.
- CGI que cierra stdout pero continúa ejecutándose.
- CGI que genera una salida muy grande.

### Concurrencia y conexiones

- Dos clientes ejecutando CGI simultáneamente.
- CGI lento mientras otros clientes siguen respondiendo.
- Cliente que desconecta mientras CGI sigue ejecutándose.
- Peticiones pipelined detrás de una petición CGI.
- Keep-alive después de CGI.
- CGI con timeout y posterior petición del mismo cliente.
- Cierre del servidor mientras hay varios CGI activos.

### Cabeceras

- Varias cabeceras normales repetidas.
- Cabeceras repetidas con distinto uso de mayúsculas.
- Varios Set-Cookie.
- Content-Length incorrecto generado por CGI.
- Content-Type duplicado.
- Status incorrecto.
- Connection o Transfer-Encoding generados por CGI.

### Integración HTTP

- GET estático sigue funcionando.
- POST convencional sigue funcionando.
- DELETE sigue funcionando.
- 405 conserva la cabecera Allow.
- HEAD estático y HEAD CGI.
- Páginas de error personalizadas.
- Virtual hosts y diferentes roots.
- Rutas con traversal.

## 16. Cómo quiero que presentes el resultado de la revisión

No quiero que empieces reescribiendo código.

Primero quiero un diagnóstico estructurado con estas categorías:

1. **Errores reales:** comportamientos incorrectos o bugs demostrables.
2. **Riesgos importantes:** situaciones que pueden provocar bloqueos, fugas, problemas de seguridad o corrupción de respuestas.
3. **Problemas de integración:** decisiones que funcionan en CGI aislado, pero no encajan bien con la arquitectura existente.
4. **Mejoras recomendables:** cambios que aportan robustez, pero no son imprescindibles.
5. **Aspectos correctos:** decisiones actuales que conviene mantener.
6. **Aspectos que dependen del subject:** puntos que requieren contrastar las exigencias exactas de 42 antes de modificar nada.

Para cada problema identificado, indica:

- Qué sucede actualmente.
- En qué archivo y función se encuentra.
- Por qué es un problema.
- En qué situación concreta se manifiesta.
- Qué solución propones.
- Qué otras clases o funciones se verían afectadas.
- Si el cambio es imprescindible o solo recomendable.

## 17. Detalles adicionales de la revisión de ayer

Hay algunos detalles concretos que quiero que se comprueben expresamente:

### terminate() y kill()

Actualmente se llama a `kill(_pid, SIGKILL)` sin comprobar el resultado.

Revisar qué ocurre si el proceso ya ha terminado o si `kill()` falla. No debemos asumir que el proceso siempre recibe correctamente la señal.

### reapChild() y waitpid()

Analizar expresamente los diferentes resultados:

- Si `waitpid()` devuelve el PID esperado, el proceso ha sido recogido.
- Si devuelve 0 con `WNOHANG`, el proceso todavía sigue ejecutándose y debemos conservar su PID.
- Si devuelve -1 con `EINTR`, debemos reintentar.
- Si devuelve -1 por otro error, debemos tratarlo sin marcar automáticamente el proceso como recogido.

No debemos establecer `_pid = -1` independientemente del resultado de `waitpid()`.

### setupParent() y fcntl()

La configuración de los pipes no bloqueantes debe:

1. Consultar los flags actuales con `F_GETFL`.
2. Añadir `O_NONBLOCK` sin perder los flags existentes.
3. Aplicar los nuevos flags mediante `F_SETFL`.
4. Comprobar los errores de todas estas operaciones.

Si falla la preparación de alguno de los descriptores, `start()` no debe devolver éxito. Hay que garantizar la limpieza de los recursos y la terminación del proceso hijo cuando corresponda.

### runChild() y dup2()

Comprobar el resultado de las dos llamadas a `dup2()`.

Si alguna falla, el hijo no debe continuar con `chdir()`, la construcción del entorno y `execve()`. Debe terminar mediante `_exit(1)`.

### Cabeceras duplicadas: relación con el parser HTTP existente

El servidor ya tiene `HTTPRequestParser::handleDuplicateHeader()`, que normaliza nombres, combina cabeceras repetibles, utiliza `; ` para Cookie y rechaza duplicados de Host, Content-Length y Transfer-Encoding.

Esta función resuelve duplicados en las peticiones HTTP recibidas. No debe reutilizarse directamente para la salida CGI, porque son contextos diferentes.

La revisión debe comprobar cómo aprovechar el mismo criterio general sin trasladar indiscriminadamente las reglas de las peticiones a las respuestas CGI. Especial atención a Set-Cookie, que debe permitir varias cabeceras independientes.


Finalmente, propón un orden de implementación por fases, priorizando primero los bugs y los problemas de integración importantes.

**No propongas modificaciones innecesarias ni des por hecho que hay que cambiar la arquitectura. Queremos preservar lo que ya funciona y hacer una integración CGI sólida, coherente con el resto del servidor y compatible con C++98 y el subject de 42.**

