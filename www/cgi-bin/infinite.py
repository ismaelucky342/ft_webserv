#!/usr/bin/env python3
# Script CGI que no termina nunca.
# Sirve para comprobar el timeout del servidor: debe responder 504 y seguir
# atendiendo al resto de clientes.

import sys
import time

print("Content-Type: text/plain")
print()
sys.stdout.flush()
while True:
    time.sleep(1)
