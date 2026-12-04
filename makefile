CC = gcc
CFLAGS = -Wall -Wextra -pedantic -std=c11
LDFLAGS = -pthread -lrt

all: servidor cliente

servidor: servidor.c comun.h
	$(CC) $(CFLAGS) -o servidor servidor.c $(LDFLAGS)

cliente: cliente.c comun.h
	$(CC) $(CFLAGS) -o cliente cliente.c $(LDFLAGS)

clean:
	rm -f servidor cliente

.PHONY: all clean
