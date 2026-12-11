# Pruebas de la cabecera Connection (HTTP/1.0 y HTTP/1.1)

## 1. Objetivo

Comprobar que el servidor interpreta correctamente la cabecera `Connection` y aplica las reglas de persistencia de conexión de HTTP/1.0 y HTTP/1.1.

También se comprueba que puede procesar varias peticiones consecutivas dentro de una misma conexión TCP.

## 2. Pruebas realizadas

### Prueba 1. HTTP/1.1 sin cabecera Connection

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El servidor responde correctamente.
- Mantiene la conexión abierta por defecto, ya que HTTP/1.1 utiliza keep-alive de forma predeterminada.

**Resultado obtenido:** OK.

### Prueba 2. HTTP/1.1 con Connection: close

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El servidor responde correctamente.
- Cierra la conexión después de enviar la respuesta.

**Resultado obtenido:** OK.

### Prueba 3. HTTP/1.1 con Connection: keep-alive

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nConnection: keep-alive\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El servidor responde correctamente.
- Mantiene la conexión abierta.

**Resultado obtenido:** OK.

### Prueba 4. HTTP/1.1 con varios tokens: keep-alive, close

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nConnection: keep-alive, close\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El servidor reconoce ambos tokens.
- `close` prevalece sobre `keep-alive`.
- Cierra la conexión después de responder.

**Resultado obtenido:** OK.

### Prueba 5. HTTP/1.1 con varios tokens en orden inverso

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close, keep-alive\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El orden de los tokens no altera el resultado.
- `close` prevalece y el servidor cierra la conexión.

**Resultado obtenido:** OK.

### Prueba 6. HTTP/1.1 con un token desconocido

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nConnection: upgrade\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El token `upgrade` no modifica la persistencia.
- El servidor mantiene la conexión por defecto.

**Resultado obtenido:** OK.

### Prueba 7. HTTP/1.0 sin cabecera Connection

```bash
printf 'GET / HTTP/1.0\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El servidor responde correctamente.
- Cierra la conexión después de responder, ya que HTTP/1.0 no mantiene conexiones por defecto.

**Resultado obtenido:** OK.

### Prueba 8. HTTP/1.0 con Connection: keep-alive

```bash
printf 'GET / HTTP/1.0\r\nConnection: keep-alive\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El servidor responde correctamente.
- Mantiene la conexión abierta porque el cliente lo solicita expresamente.

**Resultado obtenido:** OK.

### Prueba 9. HTTP/1.0 con varios tokens: keep-alive, close

```bash
printf 'GET / HTTP/1.0\r\nConnection: keep-alive, close\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El servidor reconoce ambos tokens.
- `close` prevalece sobre `keep-alive`.
- Cierra la conexión después de responder.

**Resultado obtenido:** OK.

### Prueba 10. HTTP/1.0 con token desconocido

```bash
printf 'GET / HTTP/1.0\r\nConnection: upgrade\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- El servidor ignora el token desconocido a efectos de persistencia.
- Cierra la conexión por defecto.

**Resultado obtenido:** OK.

## 3. Pruebas de varias peticiones en una misma conexión

Estas pruebas comprueban que el servidor procesa correctamente peticiones consecutivas y respeta la decisión de mantener o cerrar la conexión.

### Prueba 11. HTTP/1.1: mantener la conexión y cerrar después de la segunda petición

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\n\r\nGET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- Primera petición: mantiene la conexión por defecto.
- Segunda petición: solicita cerrar la conexión.
- El servidor devuelve dos respuestas HTTP 200 y cierra después de la segunda.

**Resultado obtenido:** OK. Se reciben las dos respuestas.

### Prueba 12. HTTP/1.1: cerrar después de la primera petición

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\nGET / HTTP/1.1\r\nHost: localhost\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- Primera petición: solicita cerrar la conexión.
- El servidor responde y cierra la conexión.
- La segunda petición no se procesa.

**Resultado obtenido:** OK. Se recibe una sola respuesta.

### Prueba 13. HTTP/1.0: mantener la conexión y cerrar después de la segunda petición

```bash
printf 'GET / HTTP/1.0\r\nConnection: keep-alive\r\n\r\nGET / HTTP/1.0\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- Primera petición: solicita mantener la conexión.
- Segunda petición: no solicita mantenerla.
- El servidor devuelve dos respuestas y cierra después de la segunda.

**Resultado obtenido:** OK. Se reciben las dos respuestas.

### Prueba 14. HTTP/1.0: dos peticiones sin cabecera Connection

```bash
printf 'GET / HTTP/1.0\r\n\r\nGET / HTTP/1.0\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- Primera petición: cierra la conexión por defecto.
- La segunda petición no se procesa.

**Resultado obtenido:** OK. Se recibe una sola respuesta.

## 4. Conclusión

Todas las pruebas se han superado.

Se comprueba que:

- HTTP/1.1 mantiene la conexión por defecto.
- HTTP/1.0 cierra la conexión por defecto.
- `Connection: close` solicita cerrar la conexión.
- `Connection: keep-alive` permite mantenerla en HTTP/1.0.
- `close` prevalece sobre `keep-alive`, independientemente del orden.
- Los tokens se interpretan sin distinguir mayúsculas y minúsculas.
- Se admiten varios tokens separados por comas.
- Los tokens desconocidos no alteran la decisión de persistencia.
- El servidor procesa correctamente varias peticiones consecutivas dentro de una misma conexión TCP.