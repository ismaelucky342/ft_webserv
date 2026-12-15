"""Códigos y helpers ANSI para la salida colorida del tester."""

RESET = "\033[0m"
BOLD = "\033[1m"
CYAN = "\033[1;36m"
MAGENTA = "\033[1;35m"
BLUE = "\033[1;34m"
GREEN = "\033[1;32m"
RED = "\033[1;31m"
YELLOW = "\033[1;33m"
DIM = "\033[2m"


def paint(text, color, bold=False):
    """Devuelve el texto con color (y opcionalmente negrita) y reset."""
    prefix = color
    if bold and "\033[1;" not in color and BOLD not in color:
        prefix = BOLD + prefix
    return f"{prefix}{text}{RESET}"


def box(title, color=CYAN, width=58):
    """Dibuja un recuadro con el título centrado."""
    line = "═" * width
    return (
        f"{color}╔{line}╗{RESET}\n"
        f"{color}║{title.center(width)}║{RESET}\n"
        f"{color}╚{line}╝{RESET}"
    )


def ok_badge():
    """Devuelve la etiqueta OK en verde."""
    return paint("[OK]", GREEN, True)


def ko_badge():
    """Devuelve la etiqueta KO en rojo."""
    return paint("[KO]", RED, True)
