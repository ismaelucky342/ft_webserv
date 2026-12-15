"""Utilidades comunes del tester e2e: Fail, aserciones, Runner y call."""

import colors
from http_client import RequestError, request




class Fail(Exception):
    """Fallo de una comprobación con un detalle concreto de webserv."""


def snippet(data, limit=180):
    """Resume un body/texto para mostrarlo en los mensajes de error."""
    if isinstance(data, bytes):
        text = data.decode("latin1", "replace")
    else:
        text = str(data)
    text = text.replace("\r", "\\r").replace("\n", "\\n")
    if len(text) > limit:
        return text[:limit] + "..."
    return text


def require(condition, message):
    """Lanza Fail con el mensaje concreto si la condición no se cumple."""
    if not condition:
        raise Fail(message)


def require_status(response, expected):
    """Comprueba el código de estado exacto de la respuesta."""
    if response.status != expected:
        raise Fail(
            f"webserv devolvió {response.status} {response.reason}; "
            f"se esperaba {expected}. body={snippet(response.body)!r}"
        )


def require_2xx(response, context=""):
    """Comprueba que webserv responda con un código 2xx."""
    if not (200 <= response.status < 300):
        extra = f" ({context})" if context else ""
        raise Fail(
            f"webserv devolvió {response.status} {response.reason}; "
            f"se esperaba 2xx{extra}. body={snippet(response.body)!r}"
        )


def require_contains(response, needle, context=""):
    """Comprueba que el body de la respuesta contenga un texto."""
    if needle not in response.text():
        extra = f" ({context})" if context else ""
        raise Fail(
            f"la respuesta de webserv no contiene {needle!r}{extra}; "
            f"recibido: {snippet(response.body)!r}"
        )


class Runner:
    """Ejecuta las pruebas, imprime el resultado coloreado y guarda el resumen."""

    def __init__(self):
        self.results = []
        self.section_name = ""
        self.counter = 0

    def start_section(self, name, color=colors.CYAN):
        """Abre una sección nueva y reinicia el contador de tests."""
        self.section_name = name
        self.counter = 0
        print(flush=True)
        print(colors.box(name, color), flush=True)
        print(flush=True)

    def check(self, description, fn):
        """Ejecuta una prueba y muestra OK/KO con el detalle concreto."""
        self.counter += 1
        test_name = f"test{self.counter}"
        label = f"{self.section_name} {test_name}"
        print(
            f"{colors.paint('[' + label + ']', colors.BLUE, True)} {description}",
            flush=True,
        )
        try:
            detail = fn()
            ok = True
        except Fail as exc:
            ok = False
            detail = str(exc)
        except RequestError as exc:
            ok = False
            detail = f"error de comunicación con webserv: {exc}"
        except Exception as exc:  # salvaguarda del propio tester
            ok = False
            detail = f"error inesperado del tester: {type(exc).__name__}: {exc}"

        if ok:
            print(f"    {colors.ok_badge()} {detail}", flush=True)
        else:
            print(f"    {colors.ko_badge()} {detail}", flush=True)
        self.results.append(
            {
                "section": self.section_name,
                "test": test_name,
                "description": description,
                "ok": ok,
                "detail": detail,
            }
        )

    def summary(self):
        """Imprime el resumen final y devuelve True si todo ha ido OK."""
        total = len(self.results)
        ok_count = sum(1 for result in self.results if result["ok"])
        ko_count = total - ok_count
        print(flush=True)
        print(colors.box("RESUMEN FINAL", colors.MAGENTA), flush=True)
        failed = [result for result in self.results if not result["ok"]]
        if failed:
            print(f"{colors.paint('Pruebas fallidas:', colors.RED, True)}", flush=True)
            for result in failed:
                print(
                    f"  {colors.ko_badge()} {result['section']} {result['test']}: "
                    f"{result['description']}", flush=True
                )
                print(f"       {colors.paint(result['detail'], colors.YELLOW)}", flush=True)
        else:
            print(colors.paint("¡Todas las pruebas han pasado! 🎉", colors.GREEN, True), flush=True)
        print(flush=True)
        ok_text = colors.paint(str(ok_count), colors.GREEN, True)
        ko_text = (colors.paint(str(ko_count), colors.RED, True) if ko_count
                   else colors.paint("0", colors.GREEN, True))
        print(
            f"{colors.paint('TOTAL:', colors.CYAN, True)} {total} | "
            f"{colors.paint('OK:', colors.GREEN, True)} {ok_text} | "
            f"{colors.paint('KO:', colors.RED, True)} {ko_text}",
            flush=True,
        )
        return ko_count == 0


def _target(env, server):
    """Devuelve (host, puerto) para el servidor de pruebas indicado."""
    if server == "a":
        return "127.0.0.1", env.port_a
    if server == "b":
        return "127.0.0.1", env.port_b
    if server == "c":
        return "127.0.0.2", env.port_c
    raise ValueError(f"servidor desconocido: {server}")


def call(env, server, method, path, headers=None, body=b"", timeout=5.0,
         follow_redirects=True, chunked=False):
    """Lanza una petición HTTP contra uno de los servidores de prueba."""
    host, port = _target(env, server)
    return request(
        host, port, method, path, headers=headers, body=body, timeout=timeout,
        follow_redirects=follow_redirects, chunked=chunked,
    )


