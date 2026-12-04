#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <time.h>
#include <unistd.h>
#include <semaphore.h>
#include <sys/mman.h>
#include "comun.h"

/* Cuenta las palabras de una frase (separadas por espacios) */
static int contar_palabras(const char *frase)
{
    int palabras = 0, en_palabra = 0;
    for (; *frase != '\0'; frase++) {
        if (isspace((unsigned char)*frase)) {
            en_palabra = 0;
        } else if (!en_palabra) {
            en_palabra = 1;
            palabras++;
        }
    }
    return palabras;
}

/* Valida la frase. Regresa 1 si es valida; si no, muestra el motivo y regresa 0 */
static int validar_frase(const char *frase)
{
    const unsigned char *p;
    int palabras;

    if (frase[0] == '\0') {
        printf("Error: la frase esta vacia.\n");
        return 0;
    }
    for (p = (const unsigned char *)frase; *p != '\0'; p++) {
        if (*p < 128 && !isprint(*p)) {
            printf("Error: la frase contiene caracteres no validos.\n");
            return 0;
        }
    }
    palabras = contar_palabras(frase);
    if (palabras != NUM_PALABRAS) {
        printf("Error: la frase tiene %d palabra(s); debe tener exactamente %d.\n",
               palabras, NUM_PALABRAS);
        return 0;
    }
    return 1;
}

/* Lee una frase valida desde el teclado. Regresa 0 si la obtuvo, -1 si se cerro la entrada */
static int leer_frase(char *frase, size_t tam)
{
    for (;;) {
        size_t len;

        printf("Escribe una frase de %d palabras: ", NUM_PALABRAS);
        fflush(stdout);

        if (fgets(frase, (int)tam, stdin) == NULL) return -1;

        len = strlen(frase);
        if (len > 0 && frase[len - 1] == '\n') {
            frase[len - 1] = '\0';
        } else if (!feof(stdin)) {
            int c;
            while ((c = getchar()) != '\n' && c != EOF) { }
            printf("Error: la frase es demasiado larga (maximo %d caracteres).\n", (int)tam - 2);
            continue;
        }

        if (validar_frase(frase)) return 0;
    }
}

static int esperar_con_limite(sem_t *sem, int segundos)
{
    struct timespec limite;
    if (clock_gettime(CLOCK_REALTIME, &limite) == -1) return -1;
    limite.tv_sec += segundos;
    while (sem_timedwait(sem, &limite) == -1) {
        if (errno != EINTR) return -1;
    }
    return 0;
}

int main(void)
{
    sem_t *sem_mutex, *sem_solicitud, *sem_aceptado, *sem_dato_listo, *sem_recibido;
    MemoriaCompartida *mc;
    char frase[TAM_FRASE];
    int fd_shm;

    /* Abrir los recursos creados por el servidor */
    sem_mutex      = sem_open(SEM_MUTEX, 0);
    sem_solicitud  = sem_open(SEM_SOLICITUD, 0);
    sem_aceptado   = sem_open(SEM_ACEPTADO, 0);
    sem_dato_listo = sem_open(SEM_DATO_LISTO, 0);
    sem_recibido   = sem_open(SEM_RECIBIDO, 0);
    fd_shm         = shm_open(SHM_NOMBRE, O_RDWR, 0);
    if (sem_mutex == SEM_FAILED || sem_solicitud == SEM_FAILED || sem_aceptado == SEM_FAILED ||
        sem_dato_listo == SEM_FAILED || sem_recibido == SEM_FAILED || fd_shm == -1) {
        fprintf(stderr, "Error: el servidor no esta en ejecucion. Inicielo primero.\n");
        return EXIT_FAILURE;
    }
    mc = mmap(NULL, sizeof(MemoriaCompartida), PROT_READ | PROT_WRITE, MAP_SHARED, fd_shm, 0);
    close(fd_shm);
    if (mc == MAP_FAILED) {
        perror("mmap");
        return EXIT_FAILURE;
    }

    printf("=== Cliente (PID %d) ===\n", (int)getpid());

    /* Pedir y validar la frase antes de conectarse */
    if (leer_frase(frase, sizeof(frase)) == -1) {
        printf("\nEntrada cerrada. No se envio ninguna frase.\n");
        munmap(mc, sizeof(MemoriaCompartida));
        return EXIT_FAILURE;
    }

    /* Solo un cliente a la vez usa la memoria compartida */
    printf("Solicitando conexion al servidor...\n");
    if (sem_wait(sem_mutex) == -1) {
        perror("sem_wait");
        munmap(mc, sizeof(MemoriaCompartida));
        return EXIT_FAILURE;
    }

    sem_post(sem_solicitud);
    if (esperar_con_limite(sem_aceptado, TIEMPO_ESPERA) == -1) {
        fprintf(stderr, "Error: el servidor no respondio.\n");
        sem_post(sem_mutex);
        munmap(mc, sizeof(MemoriaCompartida));
        return EXIT_FAILURE;
    }
    printf("Conexion establecida. Enviando frase por memoria compartida...\n");

    /* Escribir la frase en la memoria compartida y avisar al hilo */
    mc->pid_cliente = getpid();
    strncpy(mc->frase, frase, TAM_FRASE - 1);
    mc->frase[TAM_FRASE - 1] = '\0';
    sem_post(sem_dato_listo);

    if (esperar_con_limite(sem_recibido, TIEMPO_ESPERA) == -1) {
        fprintf(stderr, "Error: el servidor no confirmo la recepcion.\n");
    } else {
        printf("Frase enviada y recibida por el servidor.\n");
    }

    sem_post(sem_mutex);   /* Liberar para el siguiente cliente */

    munmap(mc, sizeof(MemoriaCompartida));
    sem_close(sem_mutex);
    sem_close(sem_solicitud);
    sem_close(sem_aceptado);
    sem_close(sem_dato_listo);
    sem_close(sem_recibido);
    return EXIT_SUCCESS;
}