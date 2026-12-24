"""Creación del entorno temporal, fixtures y configuración para el tester e2e."""

import os
import shutil
import socket
import tempfile
from pathlib import Path


def _pick_free_port(host="127.0.0.1"):
    """Obtiene un puerto libre en la interfaz indicada."""
    with socket.socket(socket.AF_INET, socket.SOCK_STREAM) as sock:
        sock.bind((host, 0))
        return sock.getsockname()[1]


def _write_file(path, content, executable=False):
    """Escribe un fichero creando los directorios padre si hace falta."""
    path.parent.mkdir(parents=True, exist_ok=True)
    if isinstance(content, str):
        content = content.encode("utf-8")
    path.write_bytes(content)
    if executable:
        os.chmod(path, 0o755)


class TestEnv:
    """Entorno aislado con todos los ficheros y la configuración de prueba."""

    def __init__(self, repo_root):
        self.repo_root = Path(repo_root).resolve()
        self.tmpdir = Path(tempfile.mkdtemp(prefix="webserv_e2e_"))
        self.root_a = self.tmpdir / "site_a"
        self.root_b = self.tmpdir / "site_b"
        self.root_c = self.tmpdir / "site_interfaz2"
        self.root_d = self.tmpdir / "site_vhost"
        self.port_a = _pick_free_port()
        while True:
            self.port_b = _pick_free_port()
            if self.port_b != self.port_a:
                break
        while True:
            self.port_c = _pick_free_port("127.0.0.2")
            if self.port_c not in (self.port_a, self.port_b):
                break
        self.cgi_tester = self.tmpdir / "cgi_tester"
        self.python = shutil.which("python3") or "/usr/bin/python3"
        self.config_path = self.tmpdir / "e2e.conf"
        self.log_path = self.tmpdir / "webserv.log"
        self.has_cgi_tester = False
        self.server_pid = None
        self._create_fixtures()
        self._create_config()

    def _create_fixtures(self):
        """Crea los ficheros estáticos, scripts CGI y fixtures del tester."""
        _write_file(self.root_a / "index.html", "WEBSERV_E2E_SITE_A\n")
        _write_file(self.root_a / "empty.html", b"")
        _write_file(self.root_a / "styles.css", "body{color:red;}\n")
        _write_file(self.root_a / "data.txt", "DATA_TXT\n")
        _write_file(self.root_a / "large.txt", "L" * 102400)
        no_read = self.root_a / "no_read.txt"
        _write_file(no_read, "NO_READ\n")
        os.chmod(no_read, 0o000)
        _write_file(self.root_a / "site1" / "index.html", "WEBSERV_E2E_SITE1\n")
        _write_file(self.root_a / "site2" / "index.html", "WEBSERV_E2E_SITE2\n")
        _write_file(self.root_a / "dir" / "index.html", "DEFAULT_INDEX_DIR\n")
        _write_file(self.root_a / "list" / "visible.txt", "LIST_VISIBLE\n")
        _write_file(self.root_a / "new.html", "NEW_PAGE\n")
        _write_file(self.root_a / "head" / "index.html", "HEAD_CONTENT\n")
        _write_file(self.root_a / "errors" / "404.html", "CUSTOM_404_PAGE\n")
        _write_file(self.root_a / "delete_allowed" / "borrar.txt", "BORRAR\n")
        _write_file(self.root_a / "delete_denied" / "protegido.txt", "PROTEGIDO\n")
        (self.root_a / "upload").mkdir(parents=True, exist_ok=True)

        # Estructura oficial YoupiBanane (incluido youpla.bla, que el tester espera).
        _write_file(self.root_a / "directory" / "youpi.bad_extension", "youpi_bad_extension\n")
        _write_file(self.root_a / "directory" / "youpi.bla", "youpi_bla\n")
        _write_file(self.root_a / "directory" / "youpla.bla", "youpla_bla\n")
        _write_file(self.root_a / "directory" / "nop" / "youpi.bad_extension", "nop_youpi\n")
        _write_file(self.root_a / "directory" / "nop" / "other.pouic", "nop_pouic\n")
        _write_file(
            self.root_a / "directory" / "Yeah" / "not_happy.bad_extension",
            "yeah_not_happy\n",
        )

        _write_file(self.root_b / "index.html", "WEBSERV_E2E_SITE_B\n")
        _write_file(self.root_c / "index.html", "WEBSERV_E2E_INTERFACE_2\n")
        _write_file(self.root_d / "index.html", "WEBSERV_E2E_VHOST\n")

        self._create_cgi_scripts()
        self._copy_cgi_tester()

    def _create_cgi_scripts(self):
        """Crea los scripts CGI de prueba bajo site_a/cgi-bin."""
        cgi_dir = self.root_a / "cgi-bin"

        hello = '''#!/usr/bin/env python3
import os
import sys
method = os.environ.get("REQUEST_METHOD", "")
query = os.environ.get("QUERY_STRING", "")
body = ""
length = os.environ.get("CONTENT_LENGTH", "")
if length:
    body = sys.stdin.read(int(length))
print("Content-Type: text/plain")
print()
print("METHOD=%s" % method)
print("QUERY_STRING=%s" % query)
print("BODY=%s" % body)
'''
        relative = '''#!/usr/bin/env python3
import os
with open("relative_data.txt", "r") as f:
    data = f.read().strip()
print("Content-Type: text/plain")
print()
print("Directorio actual: %s" % os.getcwd())
print("Contenido leido: %s" % data)
'''
        pathinfo = '''#!/usr/bin/env python3
import os
print("Content-Type: text/plain")
print()
for name in ("PATH_INFO", "QUERY_STRING", "REQUEST_URI", "SCRIPT_NAME"):
    print("%s=%s" % (name, os.environ.get(name, "")))
'''
        env_script = '''#!/usr/bin/env python3
import os
print("Content-Type: text/plain")
print()
for name in ("REQUEST_METHOD", "HTTP_X_TEST", "HTTP_X_SECRET_HEADER_FOR_TEST",
             "SERVER_NAME", "SERVER_PORT", "REMOTE_ADDR"):
    print("%s=%s" % (name, os.environ.get(name, "")))
'''
        error_script = '''#!/usr/bin/env python3
print("Content-Type: text/plain")
print()
esto es un error de sintaxis sin comillas
'''
        infinite_script = '''#!/usr/bin/env python3
import sys
import time
print("Content-Type: text/plain")
print()
sys.stdout.flush()
while True:
    time.sleep(1)
'''
        close_stdout_script = '''#!/usr/bin/env python3
import os
import sys
import time
print("Content-Type: text/plain")
print()
sys.stdout.flush()
with open("close_stdout.pid", "w") as marker:
    marker.write(str(os.getpid()))
os.close(1)
while True:
    time.sleep(1)
'''
        length_alive_script = '''#!/usr/bin/env python3
import os
import sys
import time
with open("length_alive.pid", "w") as marker:
    marker.write(str(os.getpid()))
sys.stdout.write("Content-Type: text/plain\\nContent-Length: 5\\n\\nHELLO")
sys.stdout.flush()
time.sleep(3)
with open("length_alive.done", "w") as marker:
    marker.write("ok")
'''
        # Casos de Content-Length segun la query. Los que terminan en "alive"
        # solo pueden responder a tiempo si el servidor no espera a EOF.
        length_cases_script = '''#!/usr/bin/env python3
import os
import time
def out(data):
    os.write(1, data)
case = os.environ.get("QUERY_STRING", "")
if case == "split":
    for part in (b"Content-Type: text/plain\\r\\ncontent-LEN", b"gth: 10\\r\\n\\r",
                 b"\\nHELLO", b"WORLD"):
        out(part)
        time.sleep(0.2)
    time.sleep(5)
elif case == "extra":
    out(b"Content-Length: 5\\n\\nHELLOSOBRA")
    time.sleep(5)
elif case == "zero":
    out(b"Content-Length: 0\\n\\n")
    time.sleep(5)
elif case == "invalid":
    out(b"Content-Length: 5abc\\n\\nHELLOWORLD")
elif case == "overflow":
    out(b"Content-Length: 99999999999999999999999\\n\\nHELLOWORLD")
elif case == "short":
    out(b"Content-Length: 50\\n\\nHELLO")
elif case == "mixed":
    out(b"Content-Length: 10\\n\\nABC\\r\\n\\r\\nDEF")
    time.sleep(5)
'''
        status_script = '''#!/usr/bin/env python3
print("Status: 404 Not Found")
print("Content-Type: text/plain")
print()
print("STATUS_BODY")
'''
        invalid_status_script = '''#!/usr/bin/env python3
print("Status: 404aa")
print("Content-Type: text/plain")
print()
print("INVALID_STATUS_BODY")
'''
        redirect_script = '''#!/usr/bin/env python3
print("Status: 302 Found")
print("Location: /new.html")
print("Content-Type: text/plain")
print()
print("REDIRECT_CGI")
'''
        headers_script = '''#!/usr/bin/env python3
print("Content-Type: text/plain")
print("X-Cgi-Test: valor-cgi")
print("Set-Cookie: sesion=abc; Path=/")
print()
print("HEADERS_OK")
'''
        cookie_script = '''#!/usr/bin/env python3
import os
cookie = os.environ.get("HTTP_COOKIE", "")
print("Content-Type: text/plain")
if "sesion=abc" in cookie:
    print()
    print("COOKIE_OK=sesion=abc")
else:
    print("Set-Cookie: sesion=abc; Path=/")
    print()
    print("COOKIE_SET")
'''
        shell_script = '''#!/bin/sh
echo "Content-Type: text/plain"
echo ""
echo "SHELL_CGI_OK"
'''

        _write_file(cgi_dir / "hello.py", hello, executable=True)
        _write_file(cgi_dir / "relative.py", relative, executable=True)
        _write_file(cgi_dir / "pathinfo.py", pathinfo, executable=True)
        _write_file(cgi_dir / "env.py", env_script, executable=True)
        _write_file(cgi_dir / "error.py", error_script, executable=True)
        _write_file(cgi_dir / "infinite.py", infinite_script, executable=True)
        _write_file(cgi_dir / "close_stdout.py", close_stdout_script, executable=True)
        _write_file(cgi_dir / "length_alive.py", length_alive_script, executable=True)
        _write_file(cgi_dir / "length_cases.py", length_cases_script, executable=True)
        _write_file(cgi_dir / "status.py", status_script, executable=True)
        _write_file(cgi_dir / "invalid_status.py", invalid_status_script, executable=True)
        _write_file(cgi_dir / "redirect.py", redirect_script, executable=True)
        _write_file(cgi_dir / "headers.py", headers_script, executable=True)
        _write_file(cgi_dir / "cookie.py", cookie_script, executable=True)
        _write_file(cgi_dir / "relative_data.txt", "DATO_RELATIVO_CGI\n")
        _write_file(self.root_a / "cgi-sh" / "hello.sh", shell_script, executable=True)
        self._create_big_cgi_scripts()

    def _create_big_cgi_scripts(self):
        """Scripts CGI con salidas grandes (punto 2.1) bajo site_a/cgi-big.

        Por encima de 1 MiB webserv pasa el body del CGI a un fichero temporal
        y lo envía desde ahí; estos scripts prueban los dos lados del límite.
        """
        big_dir = self.root_a / "cgi-big"

        # N bytes (N en la query) de un patrón binario fijo, sin Content-Length.
        # El tester genera el mismo patrón para comparar byte a byte.
        big_output = '''#!/usr/bin/env python3
import os
size = int(os.environ.get("QUERY_STRING", "0") or 0)
os.write(1, b"Content-Type: application/octet-stream\\r\\n\\r\\n")
chunk = bytes(range(256)) * 256
while size > 0:
    size -= os.write(1, chunk[:min(size, len(chunk))])
'''
        # Content-Length de 3 MiB, escribe de más y sigue vivo sin cerrar stdout:
        # la respuesta debe llegar ya (modo fichero) y sin los bytes sobrantes.
        big_length = '''#!/usr/bin/env python3
import sys
import time
size = 3 * 1024 * 1024
out = sys.stdout.buffer
out.write(b"Content-Type: application/octet-stream\\r\\n")
out.write(b"Content-Length: %d\\r\\n\\r\\n" % size)
out.write(b"A" * size + b"SOBRA" * 1000)
out.flush()
time.sleep(5)
'''
        # Más de 16 KiB sin línea en blanco: no hay cabeceras, todo es body.
        headerless = '''#!/usr/bin/env python3
import sys
sys.stdout.write("x" * 100000)
'''
        # Anuncia un body mayor que el tope (1 GiB): webserv debe responder 502
        # en cuanto lee las cabeceras, sin esperar al body.
        huge_length = '''#!/usr/bin/env python3
import sys
import time
sys.stdout.write("Content-Type: text/plain\\r\\nContent-Length: 2000000000\\r\\n\\r\\nhola")
sys.stdout.flush()
time.sleep(5)
'''
        _write_file(big_dir / "big_output.py", big_output, executable=True)
        _write_file(big_dir / "big_length.py", big_length, executable=True)
        _write_file(big_dir / "headerless.py", headerless, executable=True)
        _write_file(big_dir / "huge_length.py", huge_length, executable=True)

    def _copy_cgi_tester(self):
        """Copia el cgi_tester del repositorio y le da permiso de ejecución."""
        source = self.repo_root / "cgi_tester"
        if not source.exists():
            return
        shutil.copy2(source, self.cgi_tester)
        os.chmod(self.cgi_tester, 0o755)
        self.has_cgi_tester = True

    def _create_config(self):
        """Genera la configuración con los puertos libres y rutas absolutas."""
        cgi_tester_line = ""
        if self.has_cgi_tester:
            cgi_tester_line = (
                f"\t\tcgi .bla {self.cgi_tester};\n"
            )
        config = f"""server {{
\tlisten 127.0.0.1:{self.port_a};
\tserver_name localhost;

\troot {self.root_a};
\tindex index.html;
\tclient_max_body_size 50000000;

\terror_page 404 /errors/404.html;

\tlocation / {{
\t\troot {self.root_a};
\t\tallowed_methods GET;
\t}}

\tlocation /site1 {{
\t\troot {self.root_a};
\t\tallowed_methods GET;
\t}}

\tlocation /site2 {{
\t\troot {self.root_a};
\t\tallowed_methods GET;
\t}}

\tlocation /dir {{
\t\troot {self.root_a};
\t\tallowed_methods GET;
\t}}

\tlocation /list {{
\t\troot {self.root_a};
\t\tautoindex on;
\t\tallowed_methods GET;
\t}}

\tlocation /old {{
\t\treturn 301 /new.html;
\t}}

\tlocation /head {{
\t\troot {self.root_a};
\t\tallowed_methods GET HEAD;
\t}}

\tlocation /cgi-bin {{
\t\troot {self.root_a};
\t\tallowed_methods GET POST;
\t\tcgi .py {self.python};
\t}}

\tlocation /cgi-big {{
\t\troot {self.root_a};
\t\tallowed_methods GET POST HEAD;
\t\tcgi .py {self.python};
\t}}

\tlocation /cgi-sh {{
\t\troot {self.root_a};
\t\tallowed_methods GET POST;
\t\tcgi .sh /bin/sh;
\t}}

\tlocation /directory {{
\t\troot {self.root_a};
\t\tindex youpi.bad_extension;
\t\tallowed_methods GET POST;
{cgi_tester_line}\t}}

\tlocation /post_body {{
\t\troot {self.root_a};
\t\tallowed_methods POST;
\t}}

\tlocation /upload {{
\t\troot {self.root_a};
\t\tallowed_methods GET POST DELETE;
\t\tupload_store {self.root_a / 'upload'};
\t}}

\tlocation /delete_allowed {{
\t\troot {self.root_a};
\t\tallowed_methods DELETE;
\t}}

\tlocation /delete_denied {{
\t\troot {self.root_a};
\t\tallowed_methods GET;
\t}}
}}

server {{
\tlisten 127.0.0.1:{self.port_a};
\tserver_name vhost.local;

\troot {self.root_d};
\tindex index.html;

\tlocation / {{
\t\troot {self.root_d};
\t\tallowed_methods GET;
\t}}
}}

server {{
\tlisten 127.0.0.1:{self.port_b};
\tserver_name bodylimit;

\troot {self.root_b};
\tindex index.html;
\tclient_max_body_size 100;

\tlocation / {{
\t\troot {self.root_b};
\t\tallowed_methods GET POST;
\t}}
}}

server {{
\tlisten 127.0.0.2:{self.port_c};
\tserver_name interfaz2;

\troot {self.root_c};
\tindex index.html;

\tlocation / {{
\t\troot {self.root_c};
\t\tallowed_methods GET;
\t}}
}}
"""
        self.config_path.write_text(config, encoding="utf-8")

    def cleanup(self):
        """Borra el directorio temporal con fixtures y configuración."""
        shutil.rmtree(self.tmpdir, ignore_errors=True)
