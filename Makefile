# Makefile - Practica 2 Sistemas Operativos
# Compila dos ejecutables separados: servidor y cliente.
# El servidor se enlaza con soporte de hilos POSIX (-pthread).

CC      = gcc
CFLAGS  = -Wall -Wextra -O2 -std=c11
LDLIBS_SERVIDOR = -pthread

# Cabeceras compartidas: si cambian, se recompila todo.
CABECERAS = protocolo.h util_red.h

all: servidor cliente

servidor: servidor.c $(CABECERAS)
	$(CC) $(CFLAGS) servidor.c -o servidor $(LDLIBS_SERVIDOR)

cliente: cliente.c $(CABECERAS)
	$(CC) $(CFLAGS) cliente.c -o cliente

# Genera un dataset grande para observar lectura desde disco.
dataset:
	chmod +x generar_dataset.sh
	./generar_dataset.sh

clean:
	rm -f servidor cliente

.PHONY: all clean dataset
