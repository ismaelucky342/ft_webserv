"""Suites de CGI: GET CGI, POST CGI, errores/timeout y subida."""

import os
import threading
import time

import colors
from common import Fail, call, require, require_2xx, require_contains, require_status, snippet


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

    def test_closed_stdout_does_not_block_loop():
        pid_file = env.root_a / "cgi-bin" / "close_stdout.pid"
        result = {}

        def request_long_cgi():
            try:
                result["response"] = call(
                    env, "a", "GET", "/cgi-bin/close_stdout.py", timeout=18.0
                )
            except Exception as error:
                result["error"] = error

        worker = threading.Thread(target=request_long_cgi, daemon=True)
        worker.start()

        deadline = time.time() + 3.0
        while not pid_file.exists() and worker.is_alive() and time.time() < deadline:
            time.sleep(0.01)
        require(pid_file.exists(), "el CGI no llegó a cerrar stdout")
        child_pid = int(pid_file.read_text())

        other_response = call(env, "a", "GET", "/cgi-bin/hello.py", timeout=3.0)
        require_status(other_response, 200)

        worker.join(timeout=20.0)
        require(not worker.is_alive(), "el CGI que cerró stdout no recibió respuesta")
        require("error" not in result, f"falló la petición CGI: {result.get('error')}")
        require_status(result["response"], 504)

        deadline = time.time() + 3.0
        while time.time() < deadline:
            try:
                os.kill(child_pid, 0)
            except ProcessLookupError:
                break
            time.sleep(0.05)
        else:
            raise Fail(f"el proceso CGI {child_pid} sigue sin recogerse tras el timeout")

        return "stdout cerrado: el loop atiende otra petición y recoge el CGI tras 504"

    def test_alive_after_errors():
        response = call(env, "a", "GET", "/cgi-bin/hello.py?after=1")
        require_status(response, 200)
        require_contains(response, "QUERY_STRING=after=1")
        return "webserv sigue vivo y sirviendo CGI después de los errores"

    runner.check("CGI con error devuelve 500", test_error_script)
    runner.check("CGI en bucle infinito devuelve 504", test_infinite_script)
    runner.check("cerrar stdout no bloquea y el CGI se recoge", test_closed_stdout_does_not_block_loop)
    runner.check("webserv sigue vivo tras los errores CGI", test_alive_after_errors)


def suite_bonus(runner, env):
    """Bonuses de la hoja: cookies/sesión y múltiples sistemas CGI."""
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

    runner.check("sistema de cookies/sesión funcional", test_cookie_session)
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


