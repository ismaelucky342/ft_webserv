"""Suites extra: navegador, errores HTTP, protocolo y stress ligero."""

import concurrent.futures
import os
import re
import shutil
import subprocess

import colors
from common import Fail, _target, call, require, require_contains, require_status
from http_client import raw_exchange, raw_sequence


def suite_browser(runner, env):
    """Pruebas típicas de navegador: listado, redirección, cabeceras y keep-alive."""
    runner.start_section("PRUEBA NAVEGADOR", colors.CYAN)

    def test_autoindex():
        response = call(env, "a", "GET", "/list/")
        require_status(response, 200)
        require_contains(response, "visible.txt", "listado de directorio")
        return "GET /list/ muestra el listado de directorio (autoindex)"

    def test_redirect():
        response = call(env, "a", "GET", "/old", follow_redirects=False)
        require_status(response, 301)
        location = response.header("location")
        require(location == "/new.html",
                f"Location recibido: {location!r}; se esperaba '/new.html'")
        return "GET /old devuelve 301 con Location: /new.html"

    def test_new_page():
        response = call(env, "a", "GET", "/new.html")
        require_status(response, 200)
        require_contains(response, "NEW_PAGE")
        return "GET /new.html devuelve la página destino de la redirección"

    def test_response_headers():
        response = call(env, "a", "GET", "/")
        require_status(response, 200)
        contentType = response.header("content-type")
        require("text/html" in contentType,
                f"Content-Type recibido: {contentType!r}; se esperaba text/html")
        length = response.header("content-length")
        require(length == str(len(response.body)),
                f"Content-Length={length!r} no coincide con {len(response.body)} bytes")
        return f"cabeceras de respuesta correctas (Content-Type={contentType}, Content-Length={length})"

    def test_keepalive_pipelining():
        host, port = _target(env, "a")
        first = (
            b"GET / HTTP/1.1\r\nHost: localhost\r\n"
            b"Connection: keep-alive\r\n\r\n"
        )
        second = (
            b"GET /site1/ HTTP/1.1\r\nHost: localhost\r\n"
            b"Connection: close\r\n\r\n"
        )
        responses = raw_sequence(
            host, port, [first, second], ["GET", "GET"], timeout=5.0
        )
        require(len(responses) == 2,
                f"se recibieron {len(responses)} respuestas; se esperaban 2")
        require_status(responses[0], 200)
        require_status(responses[1], 200)
        require_contains(responses[0], "WEBSERV_E2E_SITE_A")
        require_contains(responses[1], "WEBSERV_E2E_SITE1")
        return "dos peticiones pipelined por la misma conexión keep-alive"

    def test_http10():
        host, port = _target(env, "a")
        raw = b"GET / HTTP/1.0\r\nHost: localhost\r\n\r\n"
        response = raw_exchange(host, port, raw, method="GET")
        require_status(response, 200)
        require_contains(response, "WEBSERV_E2E_SITE_A")
        return "petición HTTP/1.0 válida devuelve 200"

    runner.check("listado de directorio con autoindex", test_autoindex)
    runner.check("redirección 301", test_redirect)
    runner.check("página destino de la redirección", test_new_page)
    runner.check("cabeceras Content-Type y Content-Length del navegador", test_response_headers)
    runner.check("keep-alive + pipelining en una conexión", test_keepalive_pipelining)
    runner.check("petición HTTP/1.0 válida", test_http10)


def suite_http_errors(runner, env):
    """Métodos desconocidos y peticiones malformadas no deben romper webserv."""
    runner.start_section("PRUEBA ERRORES HTTP", colors.RED)

    def test_unknown_method():
        response = call(env, "a", "FOO", "/", follow_redirects=False)
        require_status(response, 501)
        return "método desconocido FOO devuelve 501"

    def test_malformed_request():
        host, port = _target(env, "a")
        response = raw_exchange(host, port, b"GET\r\n\r\n", method="GET")
        require_status(response, 400)
        return "petición malformada devuelve 400"

    def test_missing_host():
        host, port = _target(env, "a")
        raw = b"GET / HTTP/1.1\r\nConnection: close\r\n\r\n"
        response = raw_exchange(host, port, raw, method="GET")
        require_status(response, 400)
        return "HTTP/1.1 sin cabecera Host devuelve 400"

    def test_alive():
        response = call(env, "a", "GET", "/")
        require_status(response, 200)
        return "webserv sigue respondiendo tras peticiones inválidas"

    runner.check("método desconocido no provoca crash", test_unknown_method)
    runner.check("petición malformada devuelve 400", test_malformed_request)
    runner.check("HTTP/1.1 sin Host devuelve 400", test_missing_host)
    runner.check("webserv sigue vivo tras errores HTTP", test_alive)


def _read_rss_kb(pid):
    """Lee la memoria residente (VmRSS) de un proceso desde /proc."""
    try:
        with open(f"/proc/{pid}/status", "r", encoding="utf-8") as status_file:
            for line in status_file:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1])
    except (OSError, ValueError, IndexError):
        return None
    return None


def suite_stress(runner, env):
    """Pruebas ligeras de concurrencia, disponibilidad, memoria y siege."""
    runner.start_section("PRUEBA STRESS", colors.MAGENTA)

    def run_parallel(total, workers, path):
        def worker(_):
            try:
                response = call(
                    env, "a", "GET", path, follow_redirects=False, timeout=5.0
                )
                return response.status, None
            except Exception as exc:  # se reporta como fallo concreto
                return None, str(exc)

        with concurrent.futures.ThreadPoolExecutor(max_workers=workers) as pool:
            return list(pool.map(worker, range(total)))

    def test_empty_page_stress():
        total = 500
        results = run_parallel(total, 20, "/empty.html")
        ok = sum(1 for status, _ in results if status == 200)
        bad = [(status, error) for status, error in results if status != 200]
        availability = ok / total * 100.0
        if availability < 99.5:
            sample = ""
            if bad:
                sample = f"; ejemplo de fallo: status={bad[0][0]}, error={bad[0][1]!r}"
            raise Fail(
                f"disponibilidad {availability:.2f}% ({ok}/{total} OK){sample}"
            )
        return f"{ok}/{total} GET /empty.html OK (disponibilidad {availability:.2f}%)"

    def test_directory_stress():
        total = 160
        results = run_parallel(total, 16, "/directory/nop/")
        ok = sum(1 for status, _ in results if status == 200)
        bad = [(status, error) for status, error in results if status != 200]
        if ok != total:
            sample = ""
            if bad:
                sample = f"; ejemplo: status={bad[0][0]}, error={bad[0][1]!r}"
            raise Fail(f"{total - ok}/{total} peticiones fallaron{sample}")
        return f"{ok}/{total} GET /directory/nop/ OK"

    def test_memory_stability():
        if env.server_pid is None:
            return "omitido: no se conoce el PID de webserv"
        before = _read_rss_kb(env.server_pid)
        if before is None:
            return "omitido: /proc no disponible para leer VmRSS"
        total = 300
        results = run_parallel(total, 10, "/empty.html")
        ok = sum(1 for status, _ in results if status == 200)
        require(ok == total, f"{total - ok}/{total} peticiones fallaron durante la medición")
        after = _read_rss_kb(env.server_pid)
        if after is None:
            return "omitido: no se pudo leer VmRSS tras el stress"
        growth = after - before
        require(
            growth < 64 * 1024,
            f"la memoria residente creció {growth} kB ({before} kB -> {after} kB); "
            "posible fuga o acumulación excesiva",
        )
        return f"memoria estable: {before} kB -> {after} kB (crecimiento {growth} kB)"

    def test_siege():
        siege = shutil.which("siege")
        if not siege:
            raise Fail(
                "siege no está instalado en el PATH; instálalo para poder ejecutar "
                "esta prueba (Arch: sudo pacman -S siege; Debian/Ubuntu: "
                "sudo apt-get install siege)"
            )
        url = f"http://127.0.0.1:{env.port_a}/empty.html"
        availabilities = []
        for round_number in (1, 2):
            try:
                proc = subprocess.run(
                    [siege, "-b", "-c", "10", "-r", "5", "-d", "1", url],
                    cwd=str(env.repo_root),
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.STDOUT,
                    text=True,
                    timeout=30.0,
                )
            except subprocess.TimeoutExpired:
                raise Fail(f"siege no terminó en 30 s (ronda {round_number})")
            output = proc.stdout or ""
            require(
                proc.returncode == 0,
                f"siege terminó con código {proc.returncode} en la ronda "
                f"{round_number}: {output[-200:]!r}",
            )
            match = re.search(r"Availability:\s+([0-9.]+)", output, re.IGNORECASE)
            if match:
                availability = float(match.group(1))
                require(
                    availability >= 99.5,
                    f"siege reportó disponibilidad {availability:.2f}% (< 99.5%) "
                    f"en la ronda {round_number}",
                )
                availabilities.append(availability)
            else:
                require(
                    "transactions" in output.lower()
                    or "availability" in output.lower(),
                    f"salida de siege inesperada en la ronda "
                    f"{round_number}: {output[-200:]!r}",
                )
                availabilities.append(None)
            failed = re.search(
                r"Failed transactions:\s+(\d+)", output, re.IGNORECASE
            )
            if failed:
                require(
                    int(failed.group(1)) == 0,
                    f"siege reportó {failed.group(1)} transacciones fallidas "
                    f"en la ronda {round_number}: {output[-200:]!r}",
                )
        alive = call(env, "a", "GET", "/empty.html")
        require_status(alive, 200)
        detail = ", ".join(
            f"{value:.2f}%" if value is not None else "OK"
            for value in availabilities
        )
        return (
            f"siege -b sobre /empty.html en 2 rondas consecutivas "
            f"(disponibilidad {detail}); servidor vivo tras siege"
        )

    def test_alive():
        response = call(env, "a", "GET", "/")
        require_status(response, 200)
        return "webserv sigue vivo tras el stress"

    runner.check("20 hilos x 25 GET /empty.html (disponibilidad >= 99.5%)", test_empty_page_stress)
    runner.check("16 hilos x 10 GET /directory/nop/", test_directory_stress)
    runner.check("memoria residente estable tras 300 peticiones", test_memory_stability)
    runner.check("siege -b sobre página vacía (disponibilidad >= 99.5%)", test_siege)
    runner.check("webserv sigue vivo tras el stress", test_alive)
