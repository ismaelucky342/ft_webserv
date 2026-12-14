#!/usr/bin/env python3
# Script CGI con un error de sintaxis a proposito.
# Sirve para comprobar que el servidor responde 500 y no se cae cuando
# el interprete no puede ejecutar el script.

print("Content-Type: text/plain")
print()
esto es un error de sintaxis sin comillas
