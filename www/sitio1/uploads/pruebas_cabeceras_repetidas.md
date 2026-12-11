# PRUEBAS DE CABECERAS DUPLICADAS

## 1. Varias cabeceras Accept y Cookie simultáneamente

**Objetivo:** Comprobar que varias cabeceras `Accept` y `Cookie` se concatenan correctamente en una misma petición, utilizando el separador correspondiente a cada una.

**Comando:**
```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nAccept: text/html\r\nAccept: application/json\r\nAccept: text/plain\r\nCookie: session=abc123\r\nCookie: theme=dark\r\nCookie: lang=es\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:**
- `200 OK`.
- Accept: `text/html, application/json, text/plain`
- Cookie: `session=abc123; theme=dark; lang=es`

## 2. Accept duplicado (dos valores)

**Objetivo:** Comprobar que dos cabeceras `Accept` se concatenan utilizando `, `.

**Comando:**
```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nAccept: text/html\r\nAccept: application/json\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:** `200 OK`. Los valores deben quedar concatenados:
`text/html, application/json`.

## 3. Accept duplicado (cuatro valores)

**Objetivo:** Comprobar que se concatenan correctamente más de dos valores de una misma cabecera.

**Comando:**
```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nAccept: text/html\r\nAccept: application/json\r\nAccept: text/plain\r\nAccept: */*\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:** `200 OK`. Los cuatro valores deben quedar concatenados con `, `.

## 4. Cookie duplicado (dos valores)

**Objetivo:** Comprobar que dos cabeceras `Cookie` se concatenan utilizando `; ` en lugar de `, `.

**Comando:**
```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nCookie: session=abc123\r\nCookie: theme=dark\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:** `200 OK`. Los valores deben quedar concatenados:
`session=abc123; theme=dark`.

## 5. Cookie duplicado (cuatro valores)

**Objetivo:** Comprobar que se concatenan correctamente más de dos valores de una misma cabecera `Cookie`.

**Comando:**
```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nCookie: session=abc123\r\nCookie: theme=dark\r\nCookie: lang=es\r\nCookie: user=miguel\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:** `200 OK`. Los cuatro valores deben quedar concatenados con `; `.

## 6. Host duplicado

**Objetivo:** Comprobar que una petición con dos cabeceras `Host` es rechazada.

**Comando:**
```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nHost: example.com\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:** `400 Bad Request`.

## 7. Content-Length duplicado

**Objetivo:** Comprobar que una petición con dos cabeceras `Content-Length` es rechazada, incluso cuando ambas contienen el mismo valor.

**Comando:**
```bash
printf 'POST / HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\nContent-Length: 0\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:** `400 Bad Request`.

## 8. Transfer-Encoding duplicado

**Objetivo:** Comprobar que una petición con dos cabeceras `Transfer-Encoding` es rechazada.

**Comando:**
```bash
printf 'POST / HTTP/1.1\r\nHost: localhost\r\nTransfer-Encoding: chunked\r\nTransfer-Encoding: chunked\r\n\r\n0\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:** `400 Bad Request`.

## 9. Mismo nombre de cabecera con distinta capitalización

**Objetivo:** Comprobar que los nombres de las cabeceras se normalizan a minúsculas antes de detectar duplicados, ya que los nombres HTTP no distinguen entre mayúsculas y minúsculas.

**Comando:**
```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nAccept: text/html\r\naccept: application/json\r\nACCEPT: text/plain\r\n\r\n' | nc 127.0.0.1 8080
```

**Resultado esperado:** `200 OK`. Los tres valores deben reconocerse como una misma cabecera y concatenarse con `, `.