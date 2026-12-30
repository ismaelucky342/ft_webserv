#!/usr/bin/env python3
"""Runner principal del tester e2e de webserv (``make test``).

Crea un entorno temporal con fixtures y configuración, arranca ./webserv,
ejecuta las suites y muestra un resumen colorido con OK/KO y errores concretos.
"""

import os
import signal
import socket
import subprocess
import sys
import time
from pathlib import Path

import colors
from fixtures import TestEnv
from common import Runner
from suites_core import (
    suite_config,
    suite_config_invalid,
    suite_delete,
    suite_get,
    suite_head,
    suite_ports,
    suite_post,
    suite_readme,
)
from suites_cgi import (
    suite_bonus,
    suite_cgi_errors,
    suite_get_cgi,
    suite_headers,
    suite_post_cgi,
    suite_upload,
)
from suites_extra import suite_browser, suite_http_errors, suite_stress
from suites_session import suite_session_restart, suite_sessions


class ServerProcess:
    """Gestiona el proceso ./webserv de pruebas y su fichero de log."""

    def __init__(self, env):
        self.env = env
        self.proc = None
        self.log_file = None

    def start(self, debug=False):
        """Arranca webserv con depuración opcional y espera a que escuche."""
        binary = self.env.repo_root / "webserv"
        if not binary.exists():
            raise RuntimeError(f"no existe el binario {binary}; ejecuta 'make' primero")
        self.log_file = open(self.env.log_path, "wb")
        process_env = os.environ.copy()
        if debug:
            process_env["WEBSERV_DEBUG"] = "1"
        self.proc = subprocess.Popen(
            [str(binary), str(self.env.config_path)],
            cwd=str(self.env.repo_root),
            stdin=subprocess.DEVNULL,
            stdout=self.log_file,
            stderr=subprocess.STDOUT,
            start_new_session=True,
            env=process_env,
        )
        pending = [
            ("127.0.0.1", self.env.port_a),
            ("127.0.0.1", self.env.port_b),
            ("127.0.0.2", self.env.port_c),
        ]
        deadline = time.time() + 6.0
        while time.time() < deadline and pending:
            if self.proc.poll() is not None:
                raise RuntimeError(
                    f"webserv terminó al arrancar (código {self.proc.returncode}).\n"
                    f"Log:\n{self.log_tail()}"
                )
            for endpoint in list(pending):
                host, port = endpoint
                try:
                    with socket.create_connection((host, port), timeout=0.2):
                        pending.remove(endpoint)
                except OSError:
                    pass
            if pending:
                time.sleep(0.05)
        if pending:
            raise RuntimeError(
                f"webserv no escuchó en los extremos {pending}.\n"
                f"Log:\n{self.log_tail()}"
            )
        self.env.server_pid = self.proc.pid

    def log_tail(self, lines=25):
        """Devuelve las últimas líneas del log de webserv."""
        try:
            content = self.env.log_path.read_text(encoding="utf-8", errors="replace")
            tail = content.splitlines()[-lines:]
            return "\n".join(tail) if tail else "(log vacío)"
        except OSError:
            return "(no se pudo leer el log)"

    def stop(self):
        """Detiene webserv (SIGTERM y, si no sale, SIGKILL) y cierra el log."""
        if self.proc is not None and self.proc.poll() is None:
            try:
                os.killpg(os.getpgid(self.proc.pid), signal.SIGTERM)
            except OSError:
                pass
            try:
                self.proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                try:
                    os.killpg(os.getpgid(self.proc.pid), signal.SIGKILL)
                except OSError:
                    pass
                try:
                    self.proc.wait(timeout=2)
                except subprocess.TimeoutExpired:
                    pass
        if self.log_file is not None:
            self.log_file.close()
            self.log_file = None


def print_banner():
    """Muestra el título colorido del tester."""
    print(flush=True)
    print(colors.box("WEBSERV E2E TESTER", colors.MAGENTA, width=70), flush=True)
    print(
        f"{colors.paint('Mezcla de tester oficial + CGI + hoja de evaluación', colors.CYAN)}",
        flush=True,
    )
    print(flush=True)


def main():
    """Punto de entrada: prepara entorno, arranca webserv y ejecuta las suites."""
    repo_root = Path(__file__).resolve().parents[2]
    print_banner()

    env = TestEnv(repo_root)
    server = ServerProcess(env)
    runner = Runner()
    exit_code = 1
    try:
        suite_readme(runner, env)
        print(
            f"\n{colors.paint('Arrancando webserv de prueba en 127.0.0.1:', colors.DIM)}"
            f"{colors.paint(str(env.port_a), colors.CYAN, True)}"
            f"{colors.paint(' , 127.0.0.1:', colors.DIM)}"
            f"{colors.paint(str(env.port_b), colors.CYAN, True)}"
            f"{colors.paint(' y 127.0.0.2:', colors.DIM)}"
            f"{colors.paint(str(env.port_c), colors.CYAN, True)}",
            flush=True,
        )
        server.start()
        suite_config(runner, env)
        suite_config_invalid(runner, env)
        suite_ports(runner, env)
        suite_get(runner, env)
        suite_head(runner, env)
        suite_get_cgi(runner, env)
        suite_post(runner, env)
        suite_post_cgi(runner, env)
        suite_delete(runner, env)
        suite_cgi_errors(runner, env)
        suite_headers(runner, env)
        suite_bonus(runner, env)
        suite_upload(runner, env)
        suite_browser(runner, env)
        suite_http_errors(runner, env)
        suite_sessions(runner, env)
        suite_stress(runner, env)
        suite_session_restart(runner, env, server)
        all_ok = runner.summary()
        exit_code = 0 if all_ok else 1
    except Exception as exc:
        print(flush=True)
        print(
            f"{colors.paint('[FATAL]', colors.RED, True)} "
            f"{colors.paint(str(exc), colors.RED)}",
            flush=True,
        )
        exit_code = 1
    finally:
        server.stop()
        env.cleanup()
    return exit_code


if __name__ == "__main__":
    sys.exit(main())
