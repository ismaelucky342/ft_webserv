"""Suites básicas: README, configuración, puertos, GET, HEAD, POST y DELETE."""

import os
import re
import signal
import subprocess
import time

import colors
from common import Fail, call, require, require_2xx, require_contains, require_status


def suite_readme(runner, env):
    """Comprueba los requisitos de README.md de la hoja de evaluación."""
    runner.start_section("PRUEBA README", colors.MAGENTA)
    readme_path = env.repo_root / "README.md"

    def readme_text():
        require(readme_path.exists(), "no existe README.md en la raíz del repositorio")
        return readme_path.read_text(encoding="utf-8", errors="replace")

    def test_first_line():
        text = readme_text()
        lines = text.splitlines()
        require(bool(lines), "README.md está vacío")
        first = lines[0].strip()
        pattern = r"^\*This project has been created as part of the 42 curriculum by [^*]+\*$"
        require(
            bool(re.match(pattern, first)),
            f"primera línea incorrecta; se esperaba en cursiva el formato del subject, "
            f"recibido: {first!r}",
        )
        return f"primera línea correcta: {first}"

    def test_sections():
        text = readme_text()
        missing = []
        for heading in ("Description", "Instructions", "Resources"):
            if not re.search(rf"(?im)^#+\s*{heading}\s*$", text):
                missing.append(heading)
        require(not missing, f"faltan secciones obligatorias en README.md: {', '.join(missing)}")
        return "secciones Description, Instructions y Resources presentes"

    def test_ai_usage():
        text = readme_text()
        match = re.search(r"(?im)^##\s*Resources\s*$", text)
        require(bool(match), "no se encuentra la sección Resources en README.md")
        resources = text[match.end():]
        require(
            bool(re.search(r"\bAI\b|inteligencia artificial|\bIA\b", resources, re.IGNORECASE)),
            "la sección Resources no explica cómo se ha usado la IA",
        )
        return "Resources incluye explicación del uso de IA"

    runner.check("primera línea obligatoria del README en cursiva", test_first_line)
    runner.check("secciones Description / Instructions / Resources", test_sections)
    runner.check("explicación del uso de IA en Resources", test_ai_usage)


def suite_config(runner, env):
    """Pruebas de configuración de la hoja de evaluación."""
    runner.start_section("PRUEBA CONFIG", colors.YELLOW)

    def test_custom_error_page():
        response = call(env, "a", "GET", "/no-existe", follow_redirects=False)
        require_status(response, 404)
        require_contains(response, "CUSTOM_404_PAGE", "página de error personalizada")
        return "404 sirve la página de error configurada"

    def test_body_limit_exceeded():
        response = call(
            env, "b", "POST", "/", headers={"Content-Type": "text/plain"},
            body=b"A" * 200,
        )
        require_status(response, 413)
        return "body de 200 B rechazado con 413 (límite 100 B)"

    def test_body_limit_allowed():
        response = call(
            env, "b", "POST", "/", headers={"Content-Type": "text/plain"},
            body=b"A" * 50,
        )
        require_2xx(response, "body de 50 B bajo el límite de 100 B")
        return "body de 50 B aceptado con 2xx"

    def test_different_directories():
        first = call(env, "a", "GET", "/site1/")
        second = call(env, "a", "GET", "/site2/")
        require_status(first, 200)
        require_status(second, 200)
        require_contains(first, "WEBSERV_E2E_SITE1")
        require_contains(second, "WEBSERV_E2E_SITE2")
        return "/site1 y /site2 sirven directorios distintos"

    def test_default_index():
        response = call(env, "a", "GET", "/dir/")
        require_status(response, 200)
        require_contains(response, "DEFAULT_INDEX_DIR")
        return "/dir/ sirve el index por defecto"

    def test_default_error_page():
        response = call(env, "b", "GET", "/no-existe-b", follow_redirects=False)
        require_status(response, 404)
        require_contains(response, "404", "página de error por defecto")
        return "sin error_page configurada se sirve la página de error por defecto"

    def test_body_limit_101():
        response = call(
            env, "b", "POST", "/", headers={"Content-Type": "text/plain"},
            body=b"A" * 101,
        )
        require_status(response, 413)
        return "body de 101 B rechazado con 413 (límite 100 B)"

    def test_get_on_delete_only():
        response = call(env, "a", "GET", "/delete_allowed/borrar.txt")
        require_status(response, 405)
        allow = response.header("allow")
        require("DELETE" in allow,
                f"405 sin Allow con DELETE; Allow recibido: {allow!r}")
        return f"GET sobre location solo-DELETE devuelve 405 con Allow: {allow}"

    def test_allowed_methods():
        response = call(env, "a", "POST", "/", body=b"x")
        require_status(response, 405)
        allow = response.header("allow")
        require("GET" in allow, f"405 sin cabecera Allow con GET; Allow recibido: {allow!r}")
        return f"POST sobre location solo-GET devuelve 405 con Allow: {allow}"

    runner.check("página de error 404 personalizada desde config", test_custom_error_page)
    runner.check("página de error 404 por defecto sin error_page", test_default_error_page)
    runner.check("límite client_max_body_size: body mayor (200 B)", test_body_limit_exceeded)
    runner.check("límite client_max_body_size: body mayor (101 B)", test_body_limit_101)
    runner.check("límite client_max_body_size: body menor aceptado", test_body_limit_allowed)
    runner.check("rutas a directorios distintos", test_different_directories)
    runner.check("fichero por defecto al pedir un directorio", test_default_index)
    runner.check("lista de métodos permitidos por location", test_allowed_methods)
    runner.check("método no permitido en location solo-DELETE", test_get_on_delete_only)


def suite_config_invalid(runner, env):
    """Configuraciones inválidas: webserv debe rechazarlas con error claro."""
    runner.start_section("PRUEBA CONFIG INVÁLIDA", colors.RED)
    binary = env.repo_root / "webserv"

    def run_bad_config(name, content):
        conf_path = env.tmpdir / f"bad_{name}.conf"
        conf_path.write_text(content, encoding="utf-8")
        try:
            proc = subprocess.run(
                [str(binary), str(conf_path)],
                cwd=str(env.repo_root),
                stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE,
                stderr=subprocess.STDOUT,
                text=True,
                timeout=3.0,
            )
        except subprocess.TimeoutExpired:
            raise Fail(
                "webserv aceptó la configuración inválida y se quedó ejecutándose "
                "(se esperaba que terminase con error)"
            )
        output = (proc.stdout or "").strip()
        require(
            proc.returncode != 0,
            f"webserv aceptó la configuración inválida (código {proc.returncode}); "
            f"salida: {output[:160]!r}",
        )
        require(
            bool(output),
            "webserv rechazó la configuración pero no mostró ningún mensaje de error",
        )
        last_line = output.splitlines()[-1]
        return f"rechazada con código {proc.returncode}: {last_line[:140]}"

    def test_duplicate_listen():
        content = (
            f"server {{\n\tlisten 127.0.0.1:{env.port_a};\n\tserver_name dup;\n}}\n"
            f"server {{\n\tlisten 127.0.0.1:{env.port_a};\n\tserver_name dup;\n}}\n"
        )
        return run_bad_config("dup_listen", content)

    def test_duplicate_location():
        content = (
            f"server {{\n\tlisten 127.0.0.1:{env.port_a};\n\tserver_name x;\n"
            "\tlocation /same { allowed_methods GET; }\n"
            "\tlocation /same { allowed_methods GET; }\n}\n"
        )
        return run_bad_config("dup_location", content)

    def test_unknown_directive():
        content = (
            f"server {{\n\tlisten 127.0.0.1:{env.port_a};\n\tserver_name x;\n"
            "\tinventada on;\n}\n"
        )
        return run_bad_config("unknown_directive", content)

    def test_invalid_cgi_directive():
        content = (
            f"server {{\n\tlisten 127.0.0.1:{env.port_a};\n\tserver_name x;\n"
            "\tlocation /cgi { cgi .py; }\n}\n"
        )
        return run_bad_config("invalid_cgi", content)

    def test_invalid_body_size():
        content = (
            f"server {{\n\tlisten 127.0.0.1:{env.port_a};\n\tserver_name x;\n"
            "\tclient_max_body_size 10X;\n}\n"
        )
        return run_bad_config("invalid_body_size", content)

    runner.check("listen/server_name duplicado", test_duplicate_listen)
    runner.check("location duplicada", test_duplicate_location)
    runner.check("directiva desconocida", test_unknown_directive)
    runner.check("directiva cgi incompleta", test_invalid_cgi_directive)
    runner.check("client_max_body_size inválido", test_invalid_body_size)


def suite_ports(runner, env):
    """Pruebas de múltiples puertos y virtual hosts."""
    runner.start_section("PRUEBA PUERTOS", colors.CYAN)

    def test_multiple_ports():
        first = call(env, "a", "GET", "/")
        second = call(env, "b", "GET", "/")
        require_status(first, 200)
        require_status(second, 200)
        require_contains(first, "WEBSERV_E2E_SITE_A")
        require_contains(second, "WEBSERV_E2E_SITE_B")
        return f"puertos {env.port_a} y {env.port_b} sirven sitios distintos"

    def test_virtual_host():
        response = call(env, "a", "GET", "/", headers={"Host": "vhost.local"})
        require_status(response, 200)
        require_contains(response, "WEBSERV_E2E_VHOST")
        return "mismo interface:puerto con Host vhost.local sirve otro sitio"

    def test_multiple_interfaces():
        first = call(env, "a", "GET", "/")
        third = call(env, "c", "GET", "/")
        require_status(first, 200)
        require_status(third, 200)
        require_contains(first, "WEBSERV_E2E_SITE_A")
        require_contains(third, "WEBSERV_E2E_INTERFACE_2")
        return (
            f"interfaces 127.0.0.1:{env.port_a} y 127.0.0.2:{env.port_c} "
            "sirven sitios distintos"
        )

    def test_second_process_same_port():
        binary = env.repo_root / "webserv"
        proc = subprocess.Popen(
            [str(binary), str(env.config_path)],
            cwd=str(env.repo_root),
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.STDOUT,
            text=True,
            start_new_session=True,
        )
        try:
            deadline = time.time() + 2.0
            while time.time() < deadline and proc.poll() is None:
                time.sleep(0.05)
            if proc.poll() is not None:
                output = (proc.stdout.read() if proc.stdout else "").strip()
                require(
                    proc.returncode != 0,
                    f"el segundo webserv terminó con código {proc.returncode}; "
                    f"salida: {output[:160]!r}",
                )
                first = call(env, "a", "GET", "/")
                require_status(first, 200)
                return (
                    f"segundo webserv rechazado (código {proc.returncode}) "
                    "y el primero sigue vivo"
                )
            # Si el segundo consigue convivir en el puerto, matarlo y comprobar
            # que el primero sigue respondiendo de forma coherente.
            try:
                os.killpg(os.getpgid(proc.pid), signal.SIGTERM)
            except OSError:
                pass
            try:
                proc.wait(timeout=2)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
                except OSError:
                    pass
                proc.wait(timeout=1)
            first = call(env, "a", "GET", "/")
            require_status(first, 200)
            return "dos instancias conviven en el mismo puerto y el primero sigue respondiendo"
        finally:
            if proc.poll() is None:
                try:
                    os.killpg(os.getpgid(proc.pid), signal.SIGKILL)
                except OSError:
                    pass
                try:
                    proc.wait(timeout=1)
                except Exception:
                    pass
            if proc.stdout:
                proc.stdout.close()

    runner.check("múltiples sitios en interfaces/puertos distintos", test_multiple_ports)
    runner.check("múltiples interfaces distintas sirven sitios distintos", test_multiple_interfaces)
    runner.check("virtual host en el mismo interface:puerto", test_virtual_host)
    runner.check("lanzar dos webserv con el mismo interface:puerto", test_second_process_same_port)


def suite_get(runner, env):
    """Casos GET estáticos y los GET del tester oficial (YoupiBanane)."""
    runner.start_section("PRUEBA GET", colors.CYAN)

    def test_root():
        response = call(env, "a", "GET", "/")
        require_status(response, 200)
        require_contains(response, "WEBSERV_E2E_SITE_A")
        return "GET / devuelve el index estático"

    def test_directory():
        response = call(env, "a", "GET", "/directory")
        require_status(response, 200)
        require_contains(response, "youpi_bad_extension")
        return "GET /directory (siguiendo redirección) devuelve el index"

    def test_bad_extension():
        response = call(env, "a", "GET", "/directory/youpi.bad_extension")
        require_status(response, 200)
        require_contains(response, "youpi_bad_extension")
        return "GET /directory/youpi.bad_extension devuelve el fichero"

    def test_bla_get():
        response = call(env, "a", "GET", "/directory/youpi.bla")
        require_status(response, 200)
        return "GET /directory/youpi.bla responde 200"

    def test_missing():
        response = call(env, "a", "GET", "/directory/oulalala")
        require_status(response, 404)
        return "GET /directory/oulalala devuelve 404"

    def test_nop_redirect():
        response = call(env, "a", "GET", "/directory/nop")
        require_status(response, 200)
        require_contains(response, "nop_youpi")
        return "GET /directory/nop devuelve el index de nop"

    def test_nop_slash():
        response = call(env, "a", "GET", "/directory/nop/")
        require_status(response, 200)
        require_contains(response, "nop_youpi")
        return "GET /directory/nop/ devuelve el index de nop"

    def test_nop_file():
        response = call(env, "a", "GET", "/directory/nop/other.pouic")
        require_status(response, 200)
        require_contains(response, "nop_pouic")
        return "GET /directory/nop/other.pouic devuelve el fichero"

    def test_nop_missing():
        response = call(env, "a", "GET", "/directory/nop/other.pouac")
        require_status(response, 404)
        return "GET /directory/nop/other.pouac devuelve 404"

    def test_yeah_dir():
        response = call(env, "a", "GET", "/directory/Yeah")
        require_status(response, 404)
        return "GET /directory/Yeah (sin index) devuelve 404"

    def test_yeah_file():
        response = call(env, "a", "GET", "/directory/Yeah/not_happy.bad_extension")
        require_status(response, 200)
        require_contains(response, "yeah_not_happy")
        return "GET /directory/Yeah/not_happy.bad_extension devuelve el fichero"

    def test_unknown_path():
        response = call(env, "a", "GET", "/ruta/que/no/existe")
        require_status(response, 404)
        return "GET de ruta inexistente devuelve 404"

    def test_css_content_type():
        response = call(env, "a", "GET", "/styles.css")
        require_status(response, 200)
        contentType = response.header("content-type")
        require("text/css" in contentType,
                f"Content-Type recibido: {contentType!r}; se esperaba text/css")
        length = response.header("content-length")
        require(length == str(len(response.body)),
                f"Content-Length={length!r} no coincide con el body ({len(response.body)} bytes)")
        require_contains(response, "color:red")
        return f"CSS con Content-Type={contentType} y Content-Length correcto"

    def test_large_static_file():
        response = call(env, "a", "GET", "/large.txt", timeout=10.0)
        require_status(response, 200)
        expected = b"L" * 102400
        require(len(response.body) == len(expected),
                f"se recibieron {len(response.body)} bytes; se esperaban {len(expected)}")
        require(response.body == expected, "el contenido del fichero grande no coincide")
        return "fichero estático de 100 KB servido completo"

    def test_empty_file():
        response = call(env, "a", "GET", "/empty.html")
        require_status(response, 200)
        require(response.body == b"", f"se esperaba body vacío y llegaron {len(response.body)} bytes")
        require(response.header("content-length") == "0",
                f"Content-Length={response.header('content-length')!r}; se esperaba '0'")
        return "fichero estático vacío servido con Content-Length: 0"

    def test_forbidden_file():
        if os.geteuid() == 0:
            return "omitido: ejecutando como root (root puede leer ficheros sin permisos)"
        response = call(env, "a", "GET", "/no_read.txt")
        require_status(response, 403)
        return "fichero sin permisos de lectura devuelve 403"

    runner.check("GET / devuelve el index estático", test_root)
    runner.check("GET /directory devuelve YoupiBanane/youpi.bad_extension", test_directory)
    runner.check("GET /directory/youpi.bad_extension", test_bad_extension)
    runner.check("GET /directory/youpi.bla", test_bla_get)
    runner.check("GET /directory/oulalala devuelve 404", test_missing)
    runner.check("GET /directory/nop devuelve el index de nop", test_nop_redirect)
    runner.check("GET /directory/nop/ devuelve el index de nop", test_nop_slash)
    runner.check("GET /directory/nop/other.pouic", test_nop_file)
    runner.check("GET /directory/nop/other.pouac devuelve 404", test_nop_missing)
    runner.check("GET /directory/Yeah devuelve 404", test_yeah_dir)
    runner.check("GET /directory/Yeah/not_happy.bad_extension", test_yeah_file)
    runner.check("GET de ruta inexistente devuelve 404", test_unknown_path)
    runner.check("Content-Type y Content-Length de un CSS", test_css_content_type)
    runner.check("fichero estático grande (100 KB)", test_large_static_file)
    runner.check("fichero estático vacío", test_empty_file)
    runner.check("fichero sin permisos devuelve 403", test_forbidden_file)


def suite_head(runner, env):
    """Pruebas de HEAD."""
    runner.start_section("PRUEBA HEAD", colors.BLUE)

    def test_head_not_allowed():
        response = call(env, "a", "HEAD", "/")
        require_status(response, 405)
        return "HEAD / en location solo-GET devuelve 405 (como espera el tester)"

    def test_head_allowed():
        get_response = call(env, "a", "GET", "/head/index.html")
        require_status(get_response, 200)
        response = call(env, "a", "HEAD", "/head/index.html")
        require_status(response, 200)
        expected_length = str(len(get_response.body))
        received_length = response.header("content-length")
        require(
            received_length == expected_length,
            f"HEAD devolvió Content-Length={received_length!r}; "
            f"el GET tenía {expected_length} bytes",
        )
        return f"HEAD /head/index.html devuelve 200 sin body y Content-Length={expected_length}"

    runner.check("HEAD no declarado en allowed_methods devuelve 405", test_head_not_allowed)
    runner.check("HEAD declarado devuelve mismas cabeceras que GET", test_head_allowed)



def suite_post(runner, env):
    """Pruebas de POST que no van a CGI."""
    runner.start_section("PRUEBA POST", colors.YELLOW)

    def test_post_empty():
        response = call(env, "a", "POST", "/post_body", body=b"")
        require_2xx(response, "POST /post_body sin body")
        return "POST /post_body vacío devuelve 2xx"

    def test_post_body():
        response = call(
            env, "a", "POST", "/post_body",
            headers={"Content-Type": "text/plain"}, body=b"hola",
        )
        require_2xx(response, "POST /post_body con body")
        return "POST /post_body con body devuelve 2xx"

    def test_post_not_allowed():
        response = call(env, "a", "POST", "/", body=b"x")
        require_status(response, 405)
        return "POST sobre location solo-GET devuelve 405"

    runner.check("POST /post_body sin body", test_post_empty)
    runner.check("POST /post_body con body", test_post_body)
    runner.check("POST no permitido devuelve 405", test_post_not_allowed)



def suite_delete(runner, env):
    """Pruebas de DELETE con y sin permiso."""
    runner.start_section("PRUEBA DELETE", colors.YELLOW)
    allowed_file = env.root_a / "delete_allowed" / "borrar.txt"
    denied_file = env.root_a / "delete_denied" / "protegido.txt"

    def test_delete_allowed():
        response = call(env, "a", "DELETE", "/delete_allowed/borrar.txt")
        require_status(response, 204)
        require(not allowed_file.exists(),
                "webserv respondió 204 pero el fichero sigue existiendo en disco")
        return "DELETE permitido devuelve 204 y elimina el fichero"

    def test_delete_denied():
        response = call(env, "a", "DELETE", "/delete_denied/protegido.txt")
        require_status(response, 405)
        allow = response.header("allow")
        require("GET" in allow, f"405 sin Allow con GET; Allow recibido: {allow!r}")
        require(denied_file.exists(), "el fichero se borró pese a que DELETE no está permitido")
        return f"DELETE no permitido devuelve 405 con Allow: {allow} y no borra el fichero"

    def test_delete_missing():
        response = call(env, "a", "DELETE", "/delete_allowed/noexiste.txt")
        require_status(response, 404)
        return "DELETE de fichero inexistente devuelve 404"

    runner.check("DELETE permitido devuelve 204", test_delete_allowed)
    runner.check("DELETE no permitido devuelve 405", test_delete_denied)
    runner.check("DELETE de fichero inexistente devuelve 404", test_delete_missing)


