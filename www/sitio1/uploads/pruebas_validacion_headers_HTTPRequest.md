# Webserv – Pruebas de validación de cabeceras HTTP

## 1. Validación del nombre (Header Name)

### 1.1. Nombre válido

**Esperado:** `200 OK`

```bash
curl -v http://localhost:8080/ \
  -H 'Host: localhost' \
  -H 'X-Custom_Header: prueba'
```

### 1.2. Nombre con espacio

**Esperado:** `400 Bad Request`

```bash
curl -v http://localhost:8080/ \
  -H 'Host: localhost' \
  -H 'Content Type: prueba'
```

### 1.3. Nombre con carácter especial no permitido (@)

**Esperado:** `400 Bad Request`

```bash
curl -v http://localhost:8080/ \
  -H 'Host: localhost' \
  -H 'Content@Type: prueba'
```

### 1.4. Nombre con barra (/)

**Esperado:** `400 Bad Request`

```bash
curl -v http://localhost:8080/ \
  -H 'Host: localhost' \
  -H 'Content/Type: prueba'
```

### 1.5. Nombre con paréntesis

**Esperado:** `400 Bad Request`

```bash
curl -v http://localhost:8080/ \
  -H 'Host: localhost' \
  -H 'Content(Type): prueba'
```
### 1.6. Nombre vacío

**Esperado:** `400 Bad Request`

Se utiliza `nc` porque curl interpreta `-H ': prueba'` como una instrucción especial y no envía una cabecera con nombre vacío.

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\n: prueba\r\n\r\n' | nc 127.0.0.1 8080
```

---

## 2. Validación del valor (Header Value)

### 2.1. Valor normal

**Esperado:** `200 OK`

```bash
curl -v http://localhost:8080/ \
  -H 'Host: localhost' \
  -H 'X-Test: hola'
```
### 2.2. Valor con espacios

**Esperado:** `200 OK`

```bash
curl -v http://localhost:8080/ \
  -H 'Host: localhost' \
  -H 'X-Test: hola mundo'
```

### 2.3. Valor con tabulador (ASCII 9)

**Esperado:** `200 OK`

```bash
curl -v http://localhost:8080/ \
  -H 'Host: localhost' \
  -H $'X-Test: hola\tmundo'
```

### 2.4. Valor con carácter de control ASCII 1 (SOH)

**Esperado:** `400 Bad Request`

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nX-Test: hola\001mundo\r\n\r\n' | nc 127.0.0.1 8080
```

### 2.5. Valor con carácter ASCII 127 (DEL)

**Esperado:** `400 Bad Request`

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nX-Test: hola\177mundo\r\n\r\n' | nc 127.0.0.1 8080
```

### 2.6. Valor con CR (ASCII 13)

**Esperado:** `400 Bad Request`

```bash
printf 'GET / HTTP/1.1\r\nHost: localhost\r\nX-Test: hola\rprueba\r\n\r\n' | nc 127.0.0.1 8080
```

---

## 3. Resumen de resultados

| Validación | Caso | Resultado esperado |
|---|---|---|
| Name | Nombre válido | 200 |
| Name | Espacio | 400 |
| Name | `@` | 400 |
| Name | `/` | 400 |
| Name | Paréntesis | 400 |
| Name | Nombre vacío | 400 |
| Value | Texto normal | 200 |
| Value | Espacios | 200 |
| Value | Tabulador | 200 |
| Value | ASCII 1 | 400 |
| Value | ASCII 127 | 400 |
| Value | CR | 400 |

**Resultado:** todas las pruebas realizadas han devuelto los códigos HTTP esperados.