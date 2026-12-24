"""Suites de CGI: GET CGI, POST CGI, errores/timeout, salidas grandes y subida."""

import glob
import os
import socket
import threading
import time

import colors
from common import Fail, call, require, require_2xx, require_contains, require_status, snippet
from http_client import raw_sequence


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

    runner.check("CGI con error devuelve 500", test_error_script)
    runner.check("CGI en bucle infinito devuelve 504", test_infinite_script)
    runner.check("cerrar stdout responde y el CGI se recoge", test_closed_stdout_answers_and_reaps)
    runner.check("CGI con Content-Length que sigue vivo", test_content_length_alive)
    runner.check("CGI: casos límite de Content-Length", test_content_length_cases)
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




def _pattern_bytes(size):
    """Mismo patrón binario que genera cgi-big/big_output.py."""
    chunk = bytes(range(256)) * 256
    return (chunk * (size // len(chunk) + 1))[:size]


def _count_fds(pid):
    """Número de descriptores abiertos por un proceso (None si no hay /proc)."""
    try:
        return len(os.listdir(f"/proc/{pid}/fd"))
    except OSError:
        return None


def _read_rss_kb(pid):
    """Memoria residente (VmRSS, en kB) de un proceso (None si no hay /proc)."""
    try:
        with open(f"/proc/{pid}/status", "r", encoding="utf-8") as status_file:
            for line in status_file:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1])
    except (OSError, ValueError, IndexError):
        return None
    return None


def suite_cgi_large_output(runner, env):
    """Salidas CGI grandes (punto 2.1): memoria hasta 1 MiB, fichero temporal después.

    No se prueba la salida infinita (tope de 1 GiB): ocuparía 1 GiB en /tmp,
    que puede ser RAM (tmpfs) o no caber en las máquinas del campus.
    """
    runner.start_section("PRUEBA CGI SALIDA GRANDE", colors.MAGENTA)
    host, port = "127.0.0.1", env.port_a
    one_mib = 1024 * 1024

    def get_big(size, timeout=20.0):
        response = call(env, "a", "GET", f"/cgi-big/big_output.py?{size}", timeout=timeout)
        require_status(response, 200)
        require(response.header("content-length") == str(size),
                f"Content-Length {response.header('content-length')!r}; se esperaba {size}")
        require(response.body == _pattern_bytes(size),
                f"el body de {size} bytes no coincide byte a byte "
                f"(recibidos {len(response.body)} bytes)")
        return response

    def test_memory_file_limit():
        get_big(one_mib)
        get_big(one_mib + 1)
        return "1 MiB (memoria) y 1 MiB + 1 byte (fichero temporal) llegan idénticos"

    def test_big_file_output():
        size = 20 * one_mib
        get_big(size, timeout=30.0)
        return f"salida de {size // one_mib} MiB servida desde fichero temporal, idéntica"

    def test_content_length_file():
        size = 3 * one_mib
        start = time.time()
        response = call(env, "a", "GET", "/cgi-big/big_length.py", timeout=20.0)
        elapsed = time.time() - start
        require_status(response, 200)
        require(elapsed < 2.0,
                f"tardó {elapsed:.1f}s: webserv esperó a que el CGI terminara")
        require(response.header("content-length") == str(size),
                f"Content-Length {response.header('content-length')!r}; se esperaba {size}")
        require(response.body == b"A" * size,
                f"body de {len(response.body)} bytes; incluye bytes sobrantes o le faltan")
        return "Content-Length de 3 MiB en fichero: responde sin esperar EOF y recorta lo sobrante"

    def test_headerless():
        response = call(env, "a", "GET", "/cgi-big/headerless.py", timeout=10.0)
        require_status(response, 200)
        require(response.body == b"x" * 100000,
                f"body de {len(response.body)} bytes; se esperaban 100000 'x'")
        return "100 KB sin cabeceras (más de 16 KiB sin línea en blanco) se tratan como body"

    def test_head_keep_alive():
        size = 5 * one_mib
        requests_raw = [
            (f"HEAD /cgi-big/big_output.py?{size} HTTP/1.1\r\n"
             f"Host: localhost\r\nConnection: keep-alive\r\n\r\n").encode(),
            (f"GET /cgi-big/big_output.py?10 HTTP/1.1\r\n"
             f"Host: localhost\r\nConnection: close\r\n\r\n").encode(),
        ]
        head, following = raw_sequence(host, port, requests_raw, ["HEAD", "GET"], timeout=15.0)
        require_status(head, 200)
        require(head.header("content-length") == str(size),
                f"HEAD: Content-Length {head.header('content-length')!r}; se esperaba {size}")
        require_status(following, 200)
        require(following.body == _pattern_bytes(10),
                f"la petición tras HEAD recibió {snippet(following.body)!r}: "
                f"el HEAD envió body o rompió el keep-alive")
        return "HEAD de 5 MiB: Content-Length correcto, sin body y la conexión sigue sirviendo"

    def test_huge_content_length():
        start = time.time()
        response = call(env, "a", "GET", "/cgi-big/huge_length.py", timeout=10.0)
        elapsed = time.time() - start
        require_status(response, 502)
        require(elapsed < 2.0, f"tardó {elapsed:.1f}s; el 502 debe llegar al leer las cabeceras")
        return f"Content-Length anunciado > 1 GiB devuelve 502 en {elapsed:.2f}s"

    def test_pipelining_behind_cgi():
        requests_raw = [
            b"GET /cgi-big/big_length.py HTTP/1.1\r\nHost: localhost\r\n"
            b"Connection: keep-alive\r\n\r\n",
            b"GET /cgi-bin/hello.py?pipe=1 HTTP/1.1\r\nHost: localhost\r\n"
            b"Connection: close\r\n\r\n",
        ]
        first, second = raw_sequence(host, port, requests_raw, ["GET", "GET"], timeout=15.0)
        require_status(first, 200)
        require(first.body == b"A" * (3 * one_mib),
                f"primera respuesta de {len(first.body)} bytes; se esperaban 3 MiB")
        require_status(second, 200)
        require_contains(second, "QUERY_STRING=pipe=1")
        return "petición encadenada tras un CGI grande: se responden las dos y en orden"

    def test_parallel_bounded_memory():
        size = 5 * one_mib
        clients = 10
        pid = env.server_pid
        before = _read_rss_kb(pid) if pid else None
        peak = [before or 0]
        done = threading.Event()

        def sample_rss():
            while not done.is_set():
                rss = _read_rss_kb(pid)
                if rss is not None and rss > peak[0]:
                    peak[0] = rss
                time.sleep(0.005)

        errors = []

        def download():
            try:
                get_big(size, timeout=60.0)
            except Exception as exc:  # se agregan y se informan abajo
                errors.append(str(exc))

        sampler = threading.Thread(target=sample_rss)
        if before is not None:
            sampler.start()
        workers = [threading.Thread(target=download) for _ in range(clients)]
        for worker in workers:
            worker.start()
        for worker in workers:
            worker.join()
        done.set()
        if before is not None:
            sampler.join()
        require(not errors, f"{len(errors)}/{clients} descargas fallaron: {errors[0] if errors else ''}")
        if before is None:
            return f"{clients} x 5 MiB en paralelo correctos (memoria omitida: sin /proc)"
        growth_mb = (peak[0] - before) / 1024.0
        require(growth_mb < 40,
                f"la memoria de webserv creció {growth_mb:.1f} MB con {clients} x 5 MiB; "
                f"el body grande debería ir a fichero temporal")
        return f"{clients} x 5 MiB en paralelo correctos; pico de memoria +{growth_mb:.1f} MB"

    def test_disconnect_mid_download():
        pid = env.server_pid
        before = _count_fds(pid) if pid else None
        sock = socket.create_connection((host, port), timeout=10.0)
        try:
            sock.sendall(b"GET /cgi-big/big_output.py?20971520 HTTP/1.1\r\n"
                         b"Host: localhost\r\nConnection: close\r\n\r\n")
            received = 0
            while received < one_mib:
                data = sock.recv(65536)
                if not data:
                    break
                received += len(data)
        finally:
            sock.close()
        require(received >= one_mib, f"solo se recibieron {received} bytes antes de cortar")

        alive = call(env, "a", "GET", "/cgi-bin/hello.py?after_cut=1")
        require_status(alive, 200)
        if before is None:
            return "el cliente corta a mitad y webserv sigue vivo (fds omitidos: sin /proc)"
        deadline = time.time() + 8.0
        now = _count_fds(pid)
        while now is not None and now > before and time.time() < deadline:
            time.sleep(0.1)
            now = _count_fds(pid)
        require(now is not None and now <= before,
                f"webserv tiene {now} fds abiertos; antes del corte tenía {before} "
                f"(fichero temporal o socket sin cerrar)")
        leftovers = glob.glob("/tmp/webserv_cgi_*")
        require(not leftovers, f"quedan ficheros temporales en /tmp: {leftovers[:3]}")
        return "el cliente corta a mitad de 20 MiB: no quedan fds abiertos ni ficheros en /tmp"

    runner.check("límite memoria/fichero: 1 MiB y 1 MiB + 1", test_memory_file_limit)
    runner.check("salida de 20 MiB desde fichero temporal", test_big_file_output)
    runner.check("Content-Length grande con el CGI aún vivo", test_content_length_file)
    runner.check("salida grande sin cabeceras", test_headerless)
    runner.check("HEAD sobre salida grande y keep-alive", test_head_keep_alive)
    runner.check("Content-Length mayor que el tope devuelve 502", test_huge_content_length)
    runner.check("pipelining detrás de un CGI grande", test_pipelining_behind_cgi)
    runner.check("descargas grandes en paralelo con memoria acotada", test_parallel_bounded_memory)
    runner.check("cliente que corta a mitad de la descarga", test_disconnect_mid_download)
