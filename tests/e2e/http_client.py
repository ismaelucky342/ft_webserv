"""Cliente HTTP mínimo sobre sockets para el tester e2e.

Se usa un socket crudo (en vez de http.client) para poder enviar peticiones
con métodos desconocidos, Transfer-Encoding: chunked, cabeceras arbitrarias
y para controlar exactamente los timeouts y la lectura de respuestas.
"""

import socket
import urllib.parse
from dataclasses import dataclass


class RequestError(Exception):
    """Error de comunicación o respuesta HTTP inválida."""


@dataclass
class Response:
    """Respuesta HTTP parseada."""

    status: int
    reason: str
    headers: dict
    body: bytes
    raw_headers: list

    def text(self):
        """Devuelve el body como texto latin-1."""
        return self.body.decode("latin1", "replace")

    def header(self, name, default=""):
        """Devuelve el valor de una cabecera (case-insensitive)."""
        return self.headers.get(name.lower(), default)


def _encode_chunked(body, chunk_size=8192):
    """Codifica un body en formato Transfer-Encoding: chunked."""
    parts = []
    for start in range(0, len(body), chunk_size):
        chunk = body[start:start + chunk_size]
        parts.append(f"{len(chunk):X}\r\n".encode("ascii") + chunk + b"\r\n")
    parts.append(b"0\r\n\r\n")
    return b"".join(parts)


def _build_request(method, path, headers, body, host_header, chunked):
    """Construye los bytes completos de una petición HTTP/1.1."""
    hdrs = {}
    for key, value in headers.items():
        hdrs[key.lower()] = (key, value)

    def set_header(name, value):
        hdrs[name.lower()] = (name, value)

    if "host" not in hdrs:
        set_header("Host", host_header)
    if "user-agent" not in hdrs:
        set_header("User-Agent", "webserv-e2e-tester/1.0")
    if "accept" not in hdrs:
        set_header("Accept", "*/*")
    if "connection" not in hdrs:
        set_header("Connection", "close")

    need_content_length = bool(body) or (method.upper() in ("POST", "PUT") and not chunked)
    if chunked:
        set_header("Transfer-Encoding", "chunked")
    elif need_content_length and "content-length" not in hdrs:
        set_header("Content-Length", str(len(body)))

    lines = [f"{method} {path} HTTP/1.1"]
    for _, (name, value) in hdrs.items():
        lines.append(f"{name}: {value}")
    payload = ("\r\n".join(lines) + "\r\n\r\n").encode("latin1")
    if chunked:
        payload += _encode_chunked(body)
    elif body:
        payload += body
    return payload


def _decode_chunked(data):
    """Decodifica un body chunked y devuelve los datos sin los marcos."""
    output = []
    pos = 0
    while True:
        line_end = data.find(b"\r\n", pos)
        if line_end < 0:
            raise RequestError("respuesta chunked incompleta (sin CRLF de tamaño)")
        size_token = data[pos:line_end].split(b";", 1)[0].strip()
        try:
            size = int(size_token, 16)
        except ValueError:
            raise RequestError(f"tamaño de chunk inválido: {size_token!r}")
        pos = line_end + 2
        if size == 0:
            break
        if pos + size > len(data):
            raise RequestError("respuesta chunked truncada")
        output.append(data[pos:pos + size])
        pos += size
        if data[pos:pos + 2] != b"\r\n":
            raise RequestError("respuesta chunked sin CRLF tras el chunk")
        pos += 2
    return b"".join(output)


def _parse_header_block(head_bytes):
    """Parsea la línea de estado y las cabeceras de una respuesta."""
    head = head_bytes.decode("latin1", "replace")
    lines = head.split("\r\n")
    if not lines or not lines[0].startswith("HTTP/"):
        raise RequestError(f"línea de estado inválida: {(lines[0] if lines else '')!r}")
    parts = lines[0].split(" ", 2)
    if len(parts) < 2 or not parts[1].isdigit():
        raise RequestError(f"línea de estado inválida: {lines[0]!r}")
    status = int(parts[1])
    reason = parts[2] if len(parts) > 2 else ""

    headers = {}
    raw_headers = []
    for line in lines[1:]:
        if ":" not in line:
            continue
        key, value = line.split(":", 1)
        key = key.strip()
        value = value.strip()
        raw_headers.append((key, value))
        lower = key.lower()
        if lower in headers:
            headers[lower] += ", " + value
        else:
            headers[lower] = value
    return status, reason, headers, raw_headers


def _parse_response(raw, method):
    """Parsea una respuesta HTTP completa (cabeceras + body)."""
    sep = raw.find(b"\r\n\r\n")
    if sep < 0:
        raise RequestError(f"respuesta HTTP sin cabeceras completas: {raw[:120]!r}")
    body = raw[sep + 4:]
    status, reason, headers, raw_headers = _parse_header_block(raw[:sep])

    if method.upper() == "HEAD":
        return Response(status, reason, headers, b"", raw_headers)

    transfer_encoding = headers.get("transfer-encoding", "").lower()
    if "chunked" in transfer_encoding:
        body = _decode_chunked(body)
    elif "content-length" in headers:
        try:
            expected = int(headers["content-length"])
        except ValueError:
            expected = len(body)
        body = body[:expected]
    return Response(status, reason, headers, body, raw_headers)


def _read_all(sock):
    """Lee todo lo que envíe el servidor hasta EOF."""
    chunks = []
    while True:
        try:
            data = sock.recv(65536)
        except socket.timeout:
            raise
        except OSError as exc:
            raise RequestError(f"error leyendo del socket: {exc}")
        if not data:
            break
        chunks.append(data)
    return b"".join(chunks)


def raw_exchange(host, port, raw, timeout=5.0, method="GET"):
    """Envía bytes crudos a webserv y parsea la respuesta."""
    try:
        sock = socket.create_connection((host, port), timeout=timeout)
    except OSError as exc:
        raise RequestError(f"no se pudo conectar a {host}:{port}: {exc}")
    try:
        sock.settimeout(timeout)
        sock.sendall(raw)
        data = _read_all(sock)
    except socket.timeout:
        raise RequestError(f"webserv no respondió en {timeout:.1f}s")
    except OSError as exc:
        raise RequestError(f"error de comunicación con {host}:{port}: {exc}")
    finally:
        try:
            sock.close()
        except OSError:
            pass
    if not data:
        raise RequestError("webserv cerró la conexión sin enviar respuesta")
    return _parse_response(data, method)


class _ResponseReader:
    """Lector incremental de respuestas HTTP sobre una conexión persistente."""

    def __init__(self, sock):
        self.sock = sock
        self.buf = b""

    def _fill(self):
        data = self.sock.recv(65536)
        if not data:
            raise RequestError("webserv cerró la conexión antes de completar la respuesta")
        self.buf += data

    def read_until(self, marker):
        while marker not in self.buf:
            self._fill()
        index = self.buf.find(marker)
        chunk = self.buf[:index]
        self.buf = self.buf[index + len(marker):]
        return chunk

    def read_exact(self, size):
        while len(self.buf) < size:
            self._fill()
        chunk = self.buf[:size]
        self.buf = self.buf[size:]
        return chunk

    def read_chunked_body(self):
        parts = []
        while True:
            line = self.read_until(b"\r\n")
            token = line.split(b";", 1)[0].strip()
            try:
                size = int(token, 16)
            except ValueError:
                raise RequestError(f"tamaño de chunk inválido: {token!r}")
            if size == 0:
                while True:
                    trailer = self.read_until(b"\r\n")
                    if trailer == b"":
                        break
                break
            parts.append(self.read_exact(size))
            if self.read_exact(2) != b"\r\n":
                raise RequestError("respuesta chunked sin CRLF tras el chunk")
        return b"".join(parts)


def raw_sequence(host, port, requests_raw, methods, timeout=5.0):
    """Envía varias peticiones crudas por una sola conexión y parsea las respuestas.

    Permite probar keep-alive y pipelining: se envían todas las peticiones
    juntas y se leen las respuestas en orden sobre el mismo socket.
    """
    try:
        sock = socket.create_connection((host, port), timeout=timeout)
    except OSError as exc:
        raise RequestError(f"no se pudo conectar a {host}:{port}: {exc}")
    try:
        sock.settimeout(timeout)
        sock.sendall(b"".join(requests_raw))
        reader = _ResponseReader(sock)
        responses = []
        for method in methods:
            head_bytes = reader.read_until(b"\r\n\r\n")
            status, reason, headers, raw_headers = _parse_header_block(head_bytes)
            if method.upper() == "HEAD":
                body = b""
            elif "chunked" in headers.get("transfer-encoding", "").lower():
                body = reader.read_chunked_body()
            elif "content-length" in headers:
                try:
                    length = int(headers["content-length"])
                except ValueError:
                    length = 0
                body = reader.read_exact(length) if length > 0 else b""
            else:
                chunks = []
                if reader.buf:
                    chunks.append(reader.buf)
                    reader.buf = b""
                while True:
                    data = sock.recv(65536)
                    if not data:
                        break
                    chunks.append(data)
                body = b"".join(chunks)
            responses.append(Response(status, reason, headers, body, raw_headers))
        return responses
    except socket.timeout:
        raise RequestError(f"webserv no respondió en {timeout:.1f}s")
    except OSError as exc:
        raise RequestError(f"error de comunicación con {host}:{port}: {exc}")
    finally:
        try:
            sock.close()
        except OSError:
            pass


def _resolve_location(current_path, location):
    """Resuelve una cabecera Location (absoluta, raíz o relativa)."""
    if location.startswith("http://") or location.startswith("https://"):
        parsed = urllib.parse.urlsplit(location)
        path = parsed.path or "/"
        if parsed.query:
            path += "?" + parsed.query
        return path
    if location.startswith("/"):
        return location
    base = current_path.rsplit("/", 1)[0] + "/"
    return urllib.parse.urljoin(base, location)


def request(host, port, method, path, headers=None, body=b"", timeout=5.0,
            follow_redirects=True, chunked=False, _depth=0):
    """Realiza una petición HTTP y devuelve la Response parseada.

    Si follow_redirects es True, sigue 301/302/303/307/308 (hasta 5 saltos),
    imitando el comportamiento de un navegador o del cliente Go del tester.
    """
    if isinstance(body, str):
        body = body.encode("latin1")
    headers = dict(headers or {})
    host_header = headers.get("Host", f"{host}:{port}")
    raw = _build_request(method, path, headers, body, host_header, chunked)
    response = raw_exchange(host, port, raw, timeout=timeout, method=method)

    if (follow_redirects and _depth < 5 and
            response.status in (301, 302, 303, 307, 308)):
        location = response.header("location")
        if location:
            next_path = _resolve_location(path, location)
            next_method = method if response.status in (307, 308) else "GET"
            next_body = body if next_method == method else b""
            next_headers = {
                k: v for k, v in headers.items()
                if k.lower() not in ("content-length", "transfer-encoding", "host")
            }
            if "Host" in headers:
                next_headers["Host"] = headers["Host"]
            return request(
                host, port, next_method, next_path,
                headers=next_headers, body=next_body, timeout=timeout,
                follow_redirects=True, chunked=False, _depth=_depth + 1,
            )
    return response
