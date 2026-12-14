#!/usr/bin/env python3
# Script CGI que lee un fichero usando una ruta relativa.
# Sirve para comprobar que el CGI se ejecuta en el directorio del script.

import os

with open("relative_data.txt", "r") as data_file:
    contenido = data_file.read().strip()

print("Content-Type: text/plain")
print()
print("Directorio actual: %s" % os.getcwd())
print("Contenido leido: %s" % contenido)
