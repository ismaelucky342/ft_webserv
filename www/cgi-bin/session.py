#!/usr/bin/env python3
"""Saluda en HTML con el ID completo de la sesión de prueba de Webserv."""

import os
from html import escape

session_id = os.environ.get("WEBSERV_SESSION_ID")
message = f"¡Hola, sesión {escape(session_id)}!" if session_id else "Sesión no disponible"

print("Content-Type: text/html; charset=utf-8")
print()
print(f"""<!DOCTYPE html>
<html lang="es">
<head>
    <meta charset="utf-8">
    <meta name="viewport" content="width=device-width, initial-scale=1">
    <title>Sesión de Webserv</title>
    <style>h1 {{ overflow-wrap: anywhere; }}</style>
</head>
<body>
    <h1>{message}</h1>
</body>
</html>""")
