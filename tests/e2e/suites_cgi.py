"""Suites de CGI: GET CGI, POST CGI, errores/timeout, subida y cabeceras."""

import os
import socket
import time

import colors
from common import Fail, call, require, require_2xx, require_contains, require_status, snippet
from http_client import raw_exchange, raw_sequence


def suite_get_cgi(runner, env):
    """Pruebas de CGI por GET."""
    runner.start_section("PRUEBA GET CGI", colors.MAGENTA)

    def test_query():
        response = call(env, "a", "GET", "/cgi-bin/hello.py?name=Ismael")
        require_status(response, 200)
        require_contains(response, "METHOD=GET")
        require_contains(response, "QUERY_STRING=name=Ismael")
        return "GET con query llega al CGI como QUERY_STRING"

    def test_no_query():
        response = call(env, "a", "GET", "/cgi-bin/hello.py")
        require_status(response, 200)
        require_contains(response, "METHOD=GET")
        require_contains(response, "QUERY_STRING=")
        return "GET sin query llega con QUERY_STRING vacío"

    def test_relative_directory():
        response = call(env, "a", "GET", "/cgi-bin/relative.py")
        require_status(response, 200)
        require_contains(response, "Contenido leido: DATO_RELATIVO_CGI")
        expected_dir = str(env.root_a / "cgi-bin")
        require_contains(response, f"Directorio actual: {expected_dir}")
        return "el CGI se ejecuta en el directorio del script (rutas relativas OK)"

    def test_path_info():
        response = call(env, "a", "GET", "/cgi-bin/pathinfo.py/extra?x=1")
        require_status(response, 200)
        require_contains(response, "QUERY_STRING=x=1")
        require_contains(response, "PATH_INFO=")
        require_contains(response, "/extra")
        return "PATH_INFO y QUERY_STRING llegan al CGI"

    def test_headers_env():
        response = call(
            env, "a", "GET", "/cgi-bin/env.py",
            headers={"X-Test": "valor"},
        )
        require_status(response, 200)
        require_contains(response, "REQUEST_METHOD=GET")
        require_contains(response, "HTTP_X_TEST=valor")
        require_contains(response, "SERVER_NAME=")
        return "las cabeceras HTTP llegan al CGI como HTTP_*"

    def test_missing_script():
        response = call(env, "a", "GET", "/cgi-bin/nope.py")
        require_status(response, 404)
        return "GET de script CGI inexistente devuelve 404"

    def test_custom_headers():
        response = call(env, "a", "GET", "/cgi-bin/headers.py")
        require_status(response, 200)
        require(response.header("x-cgi-test") == "valor-cgi",
                f"cabecera X-Cgi-Test recibida: {response.header('x-cgi-test')!r}; "
                f"se esperaba 'valor-cgi'")
        cookie = response.header("set-cookie")
        require("sesion=abc" in cookie,
                f"cabecera Set-Cookie recibida: {cookie!r}; no contiene sesion=abc")
        require_contains(response, "HEADERS_OK")
        return "el CGI puede devolver cabeceras propias (X-Cgi-Test y Set-Cookie)"

    def test_status_header():
        response = call(env, "a", "GET", "/cgi-bin/status.py", follow_redirects=False)
        require_status(response, 404)
        require_contains(response, "STATUS_BODY")
        return "la cabecera CGI Status: 404 se traduce a 404 HTTP"

    def test_invalid_status_header():
        response = call(
            env, "a", "GET", "/cgi-bin/invalid_status.py",
            follow_redirects=False,
        )
        require_status(response, 500)
        return "una cabecera CGI Status mal formada devuelve 500"

    def test_redirect_status():
        response = call(env, "a", "GET", "/cgi-bin/redirect.py", follow_redirects=False)
        require_status(response, 302)
        location = response.header("location")
        require(location == "/new.html",
                f"Location recibido: {location!r}; se esperaba '/new.html'")
        require_contains(response, "REDIRECT_CGI")
        return "el CGI puede devolver Status 302 + Location"

    def test_cookie_flow():
        first = call(env, "a", "GET", "/cgi-bin/cookie.py")
        require_status(first, 200)
        require_contains(first, "COOKIE_SET")
        cookie = first.header("set-cookie")
        require("sesion=abc" in cookie,
                f"Set-Cookie recibido: {cookie!r}; no contiene sesion=abc")
        second = call(
            env, "a", "GET", "/cgi-bin/cookie.py",
            headers={"Cookie": "sesion=abc"},
        )
        require_status(second, 200)
        require_contains(second, "COOKIE_OK=sesion=abc")
        return "flujo de cookie: CGI envía Set-Cookie y recibe HTTP_COOKIE en la siguiente petición"

    def test_multiple_cgi_types():
        shell = call(env, "a", "GET", "/cgi-sh/hello.sh")
        require_status(shell, 200)
        require_contains(shell, "SHELL_CGI_OK")
        python = call(env, "a", "GET", "/cgi-bin/hello.py?tipo=py")
        require_status(python, 200)
        require_contains(python, "QUERY_STRING=tipo=py")
        return "varios tipos de CGI: Python (.py) y shell (.sh) con intérpretes distintos"

    runner.check("GET CGI con query string", test_query)
    runner.check("GET CGI sin query string", test_no_query)
    runner.check("GET CGI se ejecuta en el directorio del script", test_relative_directory)
    runner.check("GET CGI con PATH_INFO", test_path_info)
    runner.check("GET CGI recibe cabeceras HTTP como variables de entorno", test_headers_env)
    runner.check("GET CGI inexistente devuelve 404", test_missing_script)
    runner.check("CGI devuelve cabeceras propias y Set-Cookie", test_custom_headers)
    runner.check("CGI con cabecera Status: 404", test_status_header)
    runner.check("CGI con cabecera Status mal formada devuelve 500",
                 test_invalid_status_header)
    runner.check("CGI con Status 302 + Location", test_redirect_status)
    runner.check("flujo de cookies Set-Cookie / Cookie", test_cookie_flow)
    runner.check("múltiples tipos de CGI (Python y shell)", test_multiple_cgi_types)



def suite_post_cgi(runner, env):
    """Pruebas de CGI por POST (y cgi_tester oficial)."""
    runner.start_section("PRUEBA POST CGI", colors.MAGENTA)

    def require_cgi_tester():
        require(env.has_cgi_tester, "no se encontró el binario cgi_tester en el repositorio")

    def test_hello_post():
        response = call(
            env, "a", "POST", "/cgi-bin/hello.py",
            headers={"Content-Type": "text/plain"}, body=b"mensaje=hola",
        )
        require_status(response, 200)
        require_contains(response, "METHOD=POST")
        require_contains(response, "BODY=mensaje=hola")
        return "POST con Content-Length llega al CGI por stdin"

    def test_hello_chunked():
        response = call(
            env, "a", "POST", "/cgi-bin/hello.py",
            headers={"Content-Type": "text/plain"}, body=b"hello world",
            chunked=True,
        )
        require_status(response, 200)
        require_contains(response, "METHOD=POST")
        require_contains(response, "BODY=hello world")
        return "POST chunked llega des-chunkeado al CGI"

    def test_cgi_tester_basic():
        require_cgi_tester()
        response = call(env, "a", "POST", "/directory/youpi.bla", body=b"abc")
        require_status(response, 200)
        require(response.body == b"ABC",
                f"cgi_tester devolvió {snippet(response.body)!r}; se esperaba b'ABC'")
        return "POST /directory/youpi.bla ejecuta cgi_tester y devuelve ABC"

    def test_cgi_tester_large():
        require_cgi_tester()
        body = b"a" * 200000
        response = call(env, "a", "POST", "/directory/youpi.bla", body=body, timeout=20.0)
        require_status(response, 200)
        require(len(response.body) == len(body),
                f"cgi_tester devolvió {len(response.body)} bytes; se esperaban {len(body)}")
        require(response.body[:16] == b"A" * 16,
                f"el body grande no llega en mayúsculas: {snippet(response.body[:32])!r}")
        return "POST de 200 KB al CGI de cgi_tester funciona"

    def test_cgi_tester_special_header():
        require_cgi_tester()
        response = call(
            env, "a", "POST", "/directory/youpi.bla",
            headers={"X-Secret-Header-For-Test": "zzz"}, body=b"abc",
        )
        require_status(response, 200)
        require(response.body == b"zzz",
                f"cgi_tester devolvió {snippet(response.body)!r}; se esperaba b'zzz' "
                f"(cabecera X-Secret-Header-For-Test no entregada como HTTP_*)")
        return "cabecera especial X-Secret-Header-For-Test llega al CGI"

    def test_cgi_tester_youpla():
        require_cgi_tester()
        response = call(env, "a", "POST", "/directory/youpla.bla", body=b"abcd")
        require_status(response, 200)
        require(response.body == b"ABCD",
                f"cgi_tester devolvió {snippet(response.body)!r}; se esperaba b'ABCD'")
        return "POST /directory/youpla.bla ejecuta cgi_tester y devuelve ABCD"

    runner.check("POST CGI con Content-Length", test_hello_post)
    runner.check("POST CGI chunked", test_hello_chunked)
    runner.check("POST /directory/youpi.bla con cgi_tester", test_cgi_tester_basic)
    runner.check("POST grande (200 KB) a cgi_tester", test_cgi_tester_large)
    runner.check("POST a cgi_tester con cabecera especial", test_cgi_tester_special_header)
    runner.check("POST /directory/youpla.bla con cgi_tester", test_cgi_tester_youpla)



def suite_cgi_errors(runner, env):
    """Pruebas de errores y timeout de CGI (el servidor no debe caerse)."""
    runner.start_section("PRUEBA CGI ERRORES", colors.RED)

    def test_error_script():
        response = call(env, "a", "GET", "/cgi-bin/error.py", timeout=10.0)
        require_status(response, 500)
        return "script CGI con error de sintaxis devuelve 500"

    def test_infinite_script():
        start = time.time()
        response = call(env, "a", "GET", "/cgi-bin/infinite.py", timeout=20.0)
        elapsed = time.time() - start
        require_status(response, 504)
        return f"script CGI en bucle infinito devuelve 504 tras {elapsed:.1f}s"

    def wait_reaped(pid, timeout):
        """Espera a que el proceso desaparezca (un zombie sigue existiendo)."""
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                os.kill(pid, 0)
            except ProcessLookupError:
                return
            time.sleep(0.05)
        raise Fail(f"el proceso CGI {pid} sigue sin recogerse tras {timeout:.0f}s")

    def timed_get(path):
        """GET que debe responder sin esperar a que termine el proceso CGI."""
        start = time.time()
        response = call(env, "a", "GET", path, timeout=18.0)
        elapsed = time.time() - start
        require(elapsed < 2.0, f"{path} tardó {elapsed:.1f}s; se esperaba menos de 2s")
        return response

    def test_closed_stdout_answers_and_reaps():
        response = timed_get("/cgi-bin/close_stdout.py")
        require_status(response, 200)
        child_pid = int((env.root_a / "cgi-bin" / "close_stdout.pid").read_text())

        other_response = timed_get("/cgi-bin/hello.py")
        require_status(other_response, 200)

        wait_reaped(child_pid, 14.0)
        return "stdout cerrado: responde 200 al momento y mata al CGI tras el timeout"

    def test_content_length_alive():
        response = timed_get("/cgi-bin/length_alive.py")
        require_status(response, 200)
        require(response.body == b"HELLO", f"body recibido: {snippet(response.body)!r}")
        cgi_dir = env.root_a / "cgi-bin"
        require(not (cgi_dir / "length_alive.done").exists(),
                "la respuesta llegó cuando el CGI ya había terminado")

        other_response = timed_get("/cgi-bin/hello.py")
        require_status(other_response, 200)

        wait_reaped(int((cgi_dir / "length_alive.pid").read_text()), 6.0)
        require((cgi_dir / "length_alive.done").exists(),
                "el CGI murió antes de terminar su trabajo")
        return "Content-Length completo: responde sin esperar EOF y deja acabar al CGI"

    def test_content_length_cases():
        cases = (
            ("split", b"HELLOWORLD"),
            ("extra", b"HELLO"),
            ("zero", b""),
            ("invalid", b"HELLOWORLD"),
            ("overflow", b"HELLOWORLD"),
            ("short", b"HELLO"),
            ("mixed", b"ABC\r\n\r\nDEF"),
        )
        for case, expected in cases:
            response = timed_get(f"/cgi-bin/length_cases.py?{case}")
            require_status(response, 200)
            require(response.body == expected,
                    f"caso {case}: body {snippet(response.body)!r}; se esperaba {expected!r}")
            require(response.header("content-length") == str(len(expected)),
                    f"caso {case}: Content-Length {response.header('content-length')!r}")
        return "partido, sobrante, cero, inválido, desbordado, corto y separadores mezclados"

    def test_alive_after_errors():
        response = call(env, "a", "GET", "/cgi-bin/hello.py?after=1")
        require_status(response, 200)
        require_contains(response, "QUERY_STRING=after=1")
        return "webserv sigue vivo y sirviendo CGI después de los errores"

    def test_pipelined_cgi():
        requests_raw = [
            b"GET /cgi-bin/hello.py?pipe=1 HTTP/1.1\r\nHost: localhost\r\n"
            b"Connection: keep-alive\r\n\r\n",
            b"GET /cgi-bin/hello.py?pipe=2 HTTP/1.1\r\nHost: localhost\r\n"
            b"Connection: close\r\n\r\n",
        ]
        first, second = raw_sequence("127.0.0.1", env.port_a, requests_raw,
                                     ["GET", "GET"], timeout=10.0)
        require_status(first, 200)
        require_contains(first, "QUERY_STRING=pipe=1")
        require_status(second, 200)
        require_contains(second, "QUERY_STRING=pipe=2")
        return "dos peticiones CGI encadenadas en una conexión: se responden las dos y en orden"

    runner.check("CGI con error devuelve 500", test_error_script)
    runner.check("CGI en bucle infinito devuelve 504", test_infinite_script)
    runner.check("cerrar stdout responde y el CGI se recoge", test_closed_stdout_answers_and_reaps)
    runner.check("CGI con Content-Length que sigue vivo", test_content_length_alive)
    runner.check("CGI: casos límite de Content-Length", test_content_length_cases)
    runner.check("peticiones CGI encadenadas (pipelining)", test_pipelined_cgi)
    runner.check("webserv sigue vivo tras los errores CGI", test_alive_after_errors)


def suite_bonus(runner, env):
    """Comprueba las cookies de aplicación y los distintos intérpretes CGI."""
    runner.start_section("PRUEBA BONUS", colors.YELLOW)

    def test_cookie_session():
        first = call(env, "a", "GET", "/cgi-bin/cookie.py")
        require_status(first, 200)
        require_contains(first, "COOKIE_SET")
        cookie = first.header("set-cookie")
        require("sesion=abc" in cookie,
                f"Set-Cookie recibido: {cookie!r}; no contiene sesion=abc")
        second = call(
            env, "a", "GET", "/cgi-bin/cookie.py",
            headers={"Cookie": "sesion=abc"},
        )
        require_status(second, 200)
        require_contains(second, "COOKIE_OK=sesion=abc")
        return "cookie de sesión: Set-Cookie en respuesta y Cookie en la petición"

    def test_multiple_cgi_systems():
        python = call(env, "a", "GET", "/cgi-bin/hello.py")
        require_status(python, 200)
        require_contains(python, "METHOD=GET")
        shell = call(env, "a", "GET", "/cgi-sh/hello.sh")
        require_status(shell, 200)
        require_contains(shell, "SHELL_CGI_OK")
        if env.has_cgi_tester:
            bla = call(env, "a", "POST", "/directory/youpi.bla", body=b"abc")
            require_status(bla, 200)
            require(bla.body == b"ABC",
                    f"cgi_tester devolvió {snippet(bla.body)!r}; se esperaba b'ABC'")
            return "múltiples sistemas CGI: Python, shell y cgi_tester"
        return "múltiples sistemas CGI: Python y shell (cgi_tester no presente)"

    runner.check("cookies de aplicación del CGI", test_cookie_session)
    runner.check("soporte de múltiples tipos de CGI", test_multiple_cgi_systems)


def suite_upload(runner, env):
    """Pruebas de subida y recuperación de ficheros."""
    runner.start_section("PRUEBA SUBIDA", colors.CYAN)

    def test_upload():
        response = call(
            env, "a", "POST", "/upload/subida.txt",
            headers={"Content-Type": "text/plain"}, body=b"CONTENIDO_SUBIDA",
        )
        require_2xx(response, "subida de subida.txt")
        return "POST /upload/subida.txt devuelve 2xx"

    def test_download():
        response = call(env, "a", "GET", "/upload/subida.txt")
        require_status(response, 200)
        require_contains(response, "CONTENIDO_SUBIDA")
        return "GET /upload/subida.txt recupera el fichero subido"

    runner.check("subir un fichero con POST", test_upload)
    runner.check("recuperar el fichero subido con GET", test_download)


def _raw_head(host, port, path, timeout=5.0):
    """Devuelve las líneas de cabecera crudas (bytes) de una respuesta GET."""
    sock = socket.create_connection((host, port), timeout=timeout)
    try:
        sock.sendall(f"GET {path} HTTP/1.1\r\nHost: localhost\r\n"
                     f"Connection: close\r\n\r\n".encode())
        data = b""
        while b"\r\n\r\n" not in data:
            chunk = sock.recv(65536)
            if not chunk:
                break
            data += chunk
    finally:
        sock.close()
    return data.split(b"\r\n\r\n", 1)[0].split(b"\r\n")


def suite_headers(runner, env):
    """Validación de cabeceras (punto 1.7) con headerUtils, en los dos sentidos.

    Peticiones: una cabecera malformada sigue dando 400 (HTTPRequestParser).
    Salida del CGI: las mismas reglas dan 502 (el fallo es del script).
    """
    runner.start_section("PRUEBA CABECERAS", colors.CYAN)
    host, port = "127.0.0.1", env.port_a

    def raw_request_status(header_line):
        raw = (b"GET / HTTP/1.1\r\nHost: localhost\r\n" + header_line +
               b"\r\nConnection: close\r\n\r\n")
        return raw_exchange(host, port, raw).status

    def test_request_invalid_headers():
        cases = (
            (b"X Dos: v", "nombre con espacio"),
            (b"X-Uno : v", "espacio antes de ':'"),
            (b"   X-Tres: v", "obs-fold"),
            (b": sin-nombre", "nombre vacío"),
            (b"linea sin dos puntos", "sin ':'"),
            (b"X-Ctl: a\x01b", "carácter de control"),
        )
        for line, label in cases:
            status = raw_request_status(line)
            require(status == 400, f"petición con {label}: webserv devolvió {status}; se esperaba 400")
        return "petición con cabeceras malformadas: 400 (mismo comportamiento tras usar headerUtils)"

    def test_request_valid_trim():
        status = raw_request_status(b"X-Tab:\tvalor\t ")
        require(status == 200, f"webserv devolvió {status}; se esperaba 200")
        return "petición con espacios/tabuladores alrededor del valor: se aceptan (200)"

    def cgi_case(case):
        return call(env, "a", "GET", f"/cgi-bin/header_cases.py?{case}", follow_redirects=False)

    def raw_values(response, name):
        return [value for key, value in response.raw_headers if key.lower() == name]

    def test_cgi_set_cookie():
        """Comprueba las cabeceras de aplicación aunque Webserv emita otra cookie."""
        response = cgi_case("cookies")
        require_status(response, 200)
        cookies = [value for value in raw_values(response, "set-cookie")
                   if not value.startswith(f"WEBSERV_SID_{port}=")]
        require(cookies == ["a=1", "b=2"],
                f"Set-Cookie recibidas: {cookies!r}; se esperaban dos líneas ['a=1', 'b=2']")
        return "varias Set-Cookie del CGI llegan cada una en su propia línea"

    def test_cgi_repeated_generic():
        response = cgi_case("multi")
        require_status(response, 200)
        values = raw_values(response, "x-multi")
        require(values == ["1", "2"], f"X-Multi recibidas: {values!r}; se esperaban ['1', '2']")
        return "una cabecera genérica repetida se reenvía en líneas separadas"

    def test_cgi_same_content_type():
        response = cgi_case("same_ctype")
        require_status(response, 200)
        values = raw_values(response, "content-type")
        require(values == ["text/plain"],
                f"Content-Type recibidas: {values!r}; se esperaba una sola 'text/plain'")
        return "Content-Type repetido con el mismo valor: 200 y una sola cabecera"

    def test_cgi_trim():
        lines = _raw_head(host, port, "/cgi-bin/header_cases.py?trim")
        require(lines[0].startswith(b"HTTP/1.1 200"), f"línea de estado: {lines[0]!r}")
        require(b"content-type: text/plain" in lines,
                f"no se recortó el valor de Content-Type: {lines!r}")
        require(b"x-tab: valor" in lines, f"no se recortó el valor de X-Tab: {lines!r}")
        return "espacios y tabuladores alrededor del valor se recortan en la respuesta"

    def test_cgi_invalid_headers():
        cases = (
            ("ctype_conflict", "Content-Type con valores distintos"),
            ("length_conflict", "Content-Length con valores distintos"),
            ("location_conflict", "Location con valores distintos"),
            ("name_space", "nombre con espacio"),
            ("name_trailing_space", "espacio antes de ':'"),
            ("obs_fold", "obs-fold"),
            ("empty_name", "nombre vacío"),
            ("no_colon", "línea sin ':'"),
            ("cr_value", "CR suelto en el valor"),
            ("nul_value", "NUL en el valor"),
        )
        for case, label in cases:
            response = cgi_case(case)
            require(response.status == 502,
                    f"CGI con {label}: webserv devolvió {response.status}; se esperaba 502")
        return f"{len(cases)} casos de cabeceras CGI malformadas o contradictorias devuelven 502"

    def test_alive_after():
        response = call(env, "a", "GET", "/cgi-bin/headers.py")
        require_status(response, 200)
        require_contains(response, "HEADERS_OK")
        return "webserv sigue sirviendo CGI con cabeceras normales tras los errores"

    runner.check("petición con cabeceras malformadas devuelve 400", test_request_invalid_headers)
    runner.check("petición con espacios alrededor del valor se acepta", test_request_valid_trim)
    runner.check("CGI con varias Set-Cookie", test_cgi_set_cookie)
    runner.check("CGI con cabecera genérica repetida", test_cgi_repeated_generic)
    runner.check("CGI con Content-Type repetido e idéntico", test_cgi_same_content_type)
    runner.check("CGI: se recortan espacios y tabuladores del valor", test_cgi_trim)
    runner.check("CGI con cabeceras malformadas o contradictorias devuelve 502",
                 test_cgi_invalid_headers)
    runner.check("webserv sigue vivo tras cabeceras CGI inválidas", test_alive_after)
