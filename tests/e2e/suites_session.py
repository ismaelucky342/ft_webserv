"""Comprobaciones HTTP de las sesiones gestionadas por Webserv."""

import re
import socket

import colors
from common import call, require, require_status
from http_client import _parse_response, _read_all, raw_exchange, raw_sequence


def _session_cookies(response):
    """Devuelve las cabeceras que escriben cookies reservadas por Webserv."""
    return [value for key, value in response.raw_headers
            if key.lower() == "set-cookie" and value.startswith("WEBSERV_SID_")]


def _new_id(response, port):
    """Comprueba una única cookie de sesión nueva y devuelve su ID."""
    cookies = _session_cookies(response)
    require(len(cookies) == 1, "se esperaba una cookie nativa de sesión")
    match = re.fullmatch(rf"WEBSERV_SID_{port}=([0-9a-f]{{64}}); Path=/; HttpOnly; SameSite=Lax",
                         cookies[0])
    require(match is not None, "nombre, identificador o atributos de sesión incorrectos")
    require("no-store" in response.header("cache-control"), "falta no-store al crear la sesión")
    return match.group(1)


def suite_sessions(runner, env):
    """Ejecuta los casos de sesión en el servidor de pruebas ya arrancado."""
    runner.start_section("PRUEBA SESIONES", colors.CYAN)
    host, port = "127.0.0.1", env.port_a
    name = f"WEBSERV_SID_{port}"

    def test_create_and_reuse():
        """Comprueba dos clientes y la recuperación de una sesión en otro socket."""
        first = call(env, "a", "GET", "/")
        require_status(first, 200)
        sid = _new_id(first, port)
        second = call(env, "a", "GET", "/empty.html", headers={"Cookie": f"{name}={sid}"})
        require_status(second, 200)
        require(not _session_cookies(second), "una sesión conocida no se vuelve a emitir")
        other = call(env, "a", "GET", "/")
        require(_new_id(other, port) != sid, "dos clientes recibieron la misma sesión")

    def test_invalid_and_duplicate():
        """Comprueba el reemplazo con valores inválidos, ajenos o ambiguos."""
        current = _new_id(call(env, "a", "GET", "/"), port)
        unknown = "0" * 64
        for value in ("", "malformada", unknown, f"{current}; {name}={current}"):
            response = call(env, "a", "GET", "/", headers={"Cookie": f"{name}={value}"})
            require_status(response, 200)
            require(_new_id(response, port) not in (current, unknown),
                    "el reemplazo debe usar un ID nuevo generado por Webserv")
        raw = (f"GET / HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n"
               f"Cookie: {name}={current}\r\nCookie: app=ok\r\n\r\n").encode()
        response = raw_exchange(host, port, raw)
        require_status(response, 200)
        require(not _session_cookies(response), "dos cabeceras Cookie con nombres distintos son válidas")
        duplicate = raw.replace(b"Cookie: app=ok", f"Cookie: {name}={current}".encode())
        require(_new_id(raw_exchange(host, port, duplicate), port) != current,
                "se aceptó una cookie de sesión duplicada en dos cabeceras")

    def test_scope():
        """Comprueba el aislamiento de vhosts y puertos incluso reenviando el ID a mano."""
        first = _new_id(call(env, "a", "GET", "/"), port)
        vhost = call(env, "a", "GET", "/", headers={"Host": "vhost.local", "Cookie": f"{name}={first}"})
        require_status(vhost, 200)
        require(_new_id(vhost, port) != first, "el otro servidor virtual aceptó el mismo ID")
        other_port = call(env, "b", "GET", "/", headers={"Cookie": f"WEBSERV_SID_{env.port_b}={first}"})
        require_status(other_port, 200)
        require(_new_id(other_port, env.port_b) != first, "otro puerto aceptó el mismo ID")

    def test_cgi_session():
        """Comprueba la lectura desde el primer CGI y la separación de cookies nativas y de aplicación."""
        first = call(env, "a", "GET", "/cgi-bin/session.py")
        require_status(first, 200)
        sid = _new_id(first, port)
        require(first.text().splitlines() == [sid, ""], "el CGI no recibió el ID de la sesión nueva")
        second = call(env, "a", "GET", "/cgi-bin/session.py",
                      headers={"Cookie": f"theme=dark; {name}={sid}; WEBSERV_SID_1=otro"})
        require_status(second, 200)
        require(second.text().splitlines() == [sid, "theme=dark"],
                "el CGI no recibió el mismo ID o se filtraron mal las cookies")
        require(second.header("set-cookie") == "app=ok; Path=/",
                "el CGI sobrescribió la cookie reservada o perdió la propia")
        require("no-store" in second.header("cache-control"), "el CGI de una sesión existente debe usar no-store")

    def test_response_paths():
        """Comprueba la cookie en respuestas sin cuerpo, redirecciones y errores posteriores al parseo."""
        for method, path, status in (
            ("HEAD", "/head/index.html", 200), ("POST", "/post_body", 204),
            ("GET", "/old", 301), ("GET", "/no-existe-sesion", 404),
            ("DELETE", "/delete_allowed/no-existe-sesion.txt", 404),
            ("GET", "/cgi-bin/header_cases.py?name_space", 502),
        ):
            response = call(env, "a", method, path, follow_redirects=False)
            require_status(response, status)
            _new_id(response, port)
        malformed = raw_exchange(host, port, b"GET / HTTP/1.1\r\nConnection: close\r\n\r\n")
        require_status(malformed, 400)
        require(not _session_cookies(malformed), "una petición malformada no debe crear sesión")

    def test_pipelining():
        """Comprueba que una petición no hereda la cookie de otra por compartir conexión."""
        sid = _new_id(call(env, "a", "GET", "/"), port)
        segments = [
            f"GET /empty.html HTTP/1.1\r\nHost: localhost\r\nCookie: {name}={sid}\r\n\r\n".encode(),
            b"GET /empty.html HTTP/1.1\r\nHost: localhost\r\n\r\n",
            b"GET /empty.html HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n",
        ]
        known, first, second = raw_sequence(host, port, segments, ["GET"] * len(segments))
        for response in (known, first, second):
            require_status(response, 200)
        require(not _session_cookies(known), "la primera petición no reutilizó su sesión")
        require(_new_id(first, port) != _new_id(second, port), "el socket compartió dos sesiones")

    def test_fragmented_body():
        """Completa un POST partido y comprueba que recibe una única cookie nativa."""
        with socket.create_connection((host, port), timeout=5) as conn:
            conn.sendall(b"POST /post_body HTTP/1.1\r\nHost: localhost\r\n"
                         b"Content-Length: 4\r\nConnection: close\r\n\r\nab")
            conn.settimeout(0.1)
            try:
                conn.recv(1)
            except socket.timeout:
                pass
            else:
                require(False, "el servidor respondió o cerró antes de recibir todo el cuerpo")
            conn.settimeout(5)
            conn.sendall(b"cd")
            response = _parse_response(_read_all(conn), "POST")
        require_status(response, 204)
        _new_id(response, port)

    def test_capacity():
        """Llena el almacén, conserva una sesión activa y comprueba la expulsión de la más antigua."""
        oldest = _new_id(call(env, "a", "GET", "/empty.html"), port)
        active = _new_id(call(env, "a", "GET", "/empty.html"), port)
        # Usamos una ráfaga en una sola conexión para agotar varias reservas de IDs.
        close = b"GET /empty.html HTTP/1.1\r\nHost: localhost\r\nConnection: close\r\n\r\n"
        request = b"GET /empty.html HTTP/1.1\r\nHost: localhost\r\n\r\n"
        batch_size = 128
        recent = {"Cookie": f"{name}={active}"}
        for _ in range(32):
            responses = raw_sequence(host, port, [request] * (batch_size - 1) + [close],
                                     ["GET"] * batch_size)
            for response in responses:
                require_status(response, 200)
                _new_id(response, port)
            refreshed = call(env, "a", "GET", "/empty.html", headers=recent)
            require_status(refreshed, 200)
            require(not _session_cookies(refreshed), "se expulsó una sesión que seguía activa")
        replaced = call(env, "a", "GET", "/empty.html", headers={"Cookie": f"{name}={oldest}"})
        require_status(replaced, 200)
        require(_new_id(replaced, port) != oldest, "el almacén no expulsó la sesión menos reciente")

    runner.check("alta y reutilización en otra conexión", test_create_and_reuse)
    runner.check("reemplazo de cookies inválidas y duplicadas", test_invalid_and_duplicate)
    runner.check("aislamiento por servidor virtual y puerto", test_scope)
    runner.check("ID de solo lectura y cookies de aplicación CGI", test_cgi_session)
    runner.check("cookie en HEAD, POST, redirecciones y errores", test_response_paths)
    runner.check("sesiones independientes en pipelining", test_pipelining)
    runner.check("petición con cuerpo fragmentado", test_fragmented_body)
    runner.check("límite de 4096 sesiones y expulsión por inactividad", test_capacity)


def suite_session_restart(runner, env, server):
    """Reinicia el proceso temporal y comprueba el estado volátil y los registros."""
    runner.start_section("PRUEBA REINICIO DE SESIONES", colors.CYAN)

    def test_restart_and_logs():
        """Comprueba que el ID anterior caduca con el reinicio y que el log oculta ambos ID."""
        port = env.port_a
        before = _new_id(call(env, "a", "GET", "/"), port)
        server.stop()
        server.start(debug=True)
        response = call(env, "a", "GET", "/cgi-bin/session.py",
                        headers={"Cookie": f"WEBSERV_SID_{port}={before}"})
        require_status(response, 200)
        after = _new_id(response, port)
        require(after != before, "la sesión sobrevivió al reinicio")
        require(response.text().splitlines() == [after, ""], "el CGI no leyó el ID de reemplazo")
        server.stop()
        log = env.log_path.read_text(encoding="utf-8", errors="replace")
        require("Poll FDs" in log, "la depuración no estaba activa")
        require(before not in log and after not in log, "el log contiene un ID de sesión")

    runner.check("reinicio y depuración sin IDs en el log", test_restart_and_logs)
