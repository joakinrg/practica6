#define _POSIX_C_SOURCE 200809L
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <time.h>
#include <unistd.h>
#include <pthread.h>
#include <semaphore.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "comun.h"

static volatile sig_atomic_t ejecutando = 1;

/* Semaforos con nombre (comunicacion con los clientes) */
static sem_t *sem_mutex = SEM_FAILED;
static sem_t *sem_solicitud = SEM_FAILED;
static sem_t *sem_aceptado = SEM_FAILED;
static sem_t *sem_dato_listo = SEM_FAILED;
static sem_t *sem_recibido = SEM_FAILED;

/* Memoria compartida */
static int fd_shm = -1;
static MemoriaCompartida *mc = NULL;

/* Sincronizacion interna del servidor */
static sem_t sem_nueva_frase;   /* Avisa al hilo lector que se agrego una frase */
static pthread_mutex_t mutex_archivo  = PTHREAD_MUTEX_INITIALIZER;
static pthread_mutex_t mutex_pantalla = PTHREAD_MUTEX_INITIALIZER;

typedef struct {
    int id_cliente;
} DatosHilo;

static void manejar_senal(int sig)
{
    (void)sig;
    ejecutando = 0;
}

static void limpiar(void)
{
    if (mc != NULL && mc != MAP_FAILED) munmap(mc, sizeof(MemoriaCompartida));
    if (fd_shm != -1) close(fd_shm);
    shm_unlink(SHM_NOMBRE);

    if (sem_mutex != SEM_FAILED) sem_close(sem_mutex);
    if (sem_solicitud != SEM_FAILED) sem_close(sem_solicitud);
    if (sem_aceptado != SEM_FAILED) sem_close(sem_aceptado);
    if (sem_dato_listo != SEM_FAILED) sem_close(sem_dato_listo);
    if (sem_recibido != SEM_FAILED) sem_close(sem_recibido);
    sem_unlink(SEM_MUTEX);
    sem_unlink(SEM_SOLICITUD);
    sem_unlink(SEM_ACEPTADO);
    sem_unlink(SEM_DATO_LISTO);
    sem_unlink(SEM_RECIBIDO);
}

/* Espera un semaforo con limite de tiempo. Regresa 0 si lo obtuvo, -1 si no */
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

/* Agrega una frase al final del archivo "frases" */
static int guardar_frase(const char *frase)
{
    FILE *archivo;
    int ok = 0;

    pthread_mutex_lock(&mutex_archivo);
    archivo = fopen(ARCHIVO_FRASES, "a");
    if (archivo != NULL) {
        if (fprintf(archivo, "%s\n", frase) > 0) ok = 1;
        if (fclose(archivo) != 0) ok = 0;
    }
    pthread_mutex_unlock(&mutex_archivo);
    return ok ? 0 : -1;
}

/* Hilo que atiende a un cliente */
static void *atender_cliente(void *arg)
{
    DatosHilo *datos = (DatosHilo *)arg;
    char frase[TAM_FRASE];          /* Variable interna del hilo */
    pid_t pid;

    pthread_mutex_lock(&mutex_pantalla);
    printf("[Hilo cliente #%d | ID %lu] Atendiendo al cliente...\n",
           datos->id_cliente, (unsigned long)pthread_self());
    pthread_mutex_unlock(&mutex_pantalla);

    /* Esperar a que el cliente escriba la frase en la memoria compartida */
    if (esperar_con_limite(sem_dato_listo, TIEMPO_ESPERA) == -1) {
        pthread_mutex_lock(&mutex_pantalla);
        printf("[Hilo cliente #%d] El cliente no envio datos. Se cierra la conexion.\n",
               datos->id_cliente);
        pthread_mutex_unlock(&mutex_pantalla);
        free(datos);
        pthread_exit(NULL);
    }

    /* Copiar la frase de la memoria compartida a la variable interna */
    strncpy(frase, mc->frase, TAM_FRASE - 1);
    frase[TAM_FRASE - 1] = '\0';
    pid = mc->pid_cliente;

    sem_post(sem_recibido);   /* Avisar al cliente que ya se recibio */

    pthread_mutex_lock(&mutex_pantalla);
    printf("[Hilo cliente #%d] Frase recibida del cliente (PID %d): \"%s\"\n",
           datos->id_cliente, (int)pid, frase);
    pthread_mutex_unlock(&mutex_pantalla);

    /* Guardar la frase en el archivo y avisar al hilo lector */
    if (guardar_frase(frase) == 0) {
        pthread_mutex_lock(&mutex_pantalla);
        printf("[Hilo cliente #%d] Frase agregada al archivo \"%s\".\n",
               datos->id_cliente, ARCHIVO_FRASES);
        pthread_mutex_unlock(&mutex_pantalla);
        sem_post(&sem_nueva_frase);
    } else {
        pthread_mutex_lock(&mutex_pantalla);
        printf("[Hilo cliente #%d] Error: no se pudo escribir en \"%s\".\n",
               datos->id_cliente, ARCHIVO_FRASES);
        pthread_mutex_unlock(&mutex_pantalla);
    }

    free(datos);
    pthread_exit(NULL);
}

/* Hilo que lee el archivo "frases" y muestra cada frase nueva */
static void *leer_archivo(void *arg)
{
    long posicion = 0;
    struct stat info;
    char linea[TAM_FRASE + 2];
    (void)arg;

    /* Empezar desde el final actual del archivo: solo se muestran frases nuevas */
    if (stat(ARCHIVO_FRASES, &info) == 0) posicion = (long)info.st_size;

    for (;;) {
        FILE *archivo;

        /* Se entera de que hay una frase nueva mediante el semaforo */
        if (sem_wait(&sem_nueva_frase) == -1) {
            if (errno == EINTR) continue;
            break;
        }

        pthread_mutex_lock(&mutex_archivo);
        archivo = fopen(ARCHIVO_FRASES, "r");
        if (archivo == NULL) {
            pthread_mutex_unlock(&mutex_archivo);
            continue;
        }
        if (fseek(archivo, posicion, SEEK_SET) == 0) {
            while (fgets(linea, sizeof(linea), archivo) != NULL) {
                linea[strcspn(linea, "\n")] = '\0';
                pthread_mutex_lock(&mutex_pantalla);
                printf("[Hilo lector] Nueva frase en \"%s\": %s\n\n", ARCHIVO_FRASES, linea);
                pthread_mutex_unlock(&mutex_pantalla);
            }
            posicion = ftell(archivo);
        }
        fclose(archivo);
        pthread_mutex_unlock(&mutex_archivo);
    }
    pthread_exit(NULL);
}

int main(void)
{
    struct sigaction sa;
    pthread_t hilo_lector;
    int contador = 0;
    int err;

    /* Ctrl+C termina el servidor y limpia los recursos */
    sa.sa_handler = manejar_senal;
    sigemptyset(&sa.sa_mask);
    sa.sa_flags = 0;
    if (sigaction(SIGINT, &sa, NULL) == -1 || sigaction(SIGTERM, &sa, NULL) == -1) {
        perror("sigaction");
        return EXIT_FAILURE;
    }

    /* Eliminar recursos que hayan quedado de una ejecucion anterior */
    limpiar();
    mc = NULL;
    fd_shm = -1;
    sem_mutex = sem_solicitud = sem_aceptado = sem_dato_listo = sem_recibido = SEM_FAILED;

    /* Crear semaforos con nombre */
    sem_mutex      = sem_open(SEM_MUTEX,      O_CREAT | O_EXCL, 0666, 1);
    sem_solicitud  = sem_open(SEM_SOLICITUD,  O_CREAT | O_EXCL, 0666, 0);
    sem_aceptado   = sem_open(SEM_ACEPTADO,   O_CREAT | O_EXCL, 0666, 0);
    sem_dato_listo = sem_open(SEM_DATO_LISTO, O_CREAT | O_EXCL, 0666, 0);
    sem_recibido   = sem_open(SEM_RECIBIDO,   O_CREAT | O_EXCL, 0666, 0);
    if (sem_mutex == SEM_FAILED || sem_solicitud == SEM_FAILED || sem_aceptado == SEM_FAILED ||
        sem_dato_listo == SEM_FAILED || sem_recibido == SEM_FAILED) {
        perror("sem_open");
        limpiar();
        return EXIT_FAILURE;
    }

    /* Crear la memoria compartida */
    fd_shm = shm_open(SHM_NOMBRE, O_CREAT | O_RDWR, 0666);
    if (fd_shm == -1) {
        perror("shm_open");
        limpiar();
        return EXIT_FAILURE;
    }
    if (ftruncate(fd_shm, sizeof(MemoriaCompartida)) == -1) {
        perror("ftruncate");
        limpiar();
        return EXIT_FAILURE;
    }
    mc = mmap(NULL, sizeof(MemoriaCompartida), PROT_READ | PROT_WRITE, MAP_SHARED, fd_shm, 0);
    if (mc == MAP_FAILED) {
        perror("mmap");
        mc = NULL;
        limpiar();
        return EXIT_FAILURE;
    }
    memset(mc, 0, sizeof(MemoriaCompartida));

    /* Crear el hilo que lee el archivo */
    if (sem_init(&sem_nueva_frase, 0, 0) == -1) {
        perror("sem_init");
        limpiar();
        return EXIT_FAILURE;
    }
    err = pthread_create(&hilo_lector, NULL, leer_archivo, NULL);
    if (err != 0) {
        fprintf(stderr, "pthread_create (lector): %s\n", strerror(err));
        limpiar();
        return EXIT_FAILURE;
    }
    pthread_detach(hilo_lector);

    printf("Servidor iniciado (PID %d). Archivo de frases: \"%s\"\n", (int)getpid(), ARCHIVO_FRASES);
    printf("Esperando clientes... (Ctrl+C para salir)\n\n");
    fflush(stdout);

    while (ejecutando) {
        pthread_t hilo;
        DatosHilo *datos;

        /* Esperar la solicitud de conexion de un cliente */
        if (sem_wait(sem_solicitud) == -1) {
            if (errno == EINTR) continue;
            perror("sem_wait");
            break;
        }

        contador++;
        pthread_mutex_lock(&mutex_pantalla);
        printf("[Servidor] Cliente #%d conectado. Creando hilo para atenderlo...\n", contador);
        pthread_mutex_unlock(&mutex_pantalla);

        datos = malloc(sizeof(DatosHilo));
        if (datos == NULL) {
            perror("malloc");
            continue;   /* El cliente no recibe respuesta y termina por tiempo */
        }
        datos->id_cliente = contador;

        err = pthread_create(&hilo, NULL, atender_cliente, datos);
        if (err != 0) {
            fprintf(stderr, "pthread_create: %s\n", strerror(err));
            free(datos);
            continue;
        }
        pthread_detach(hilo);

        sem_post(sem_aceptado);   /* Avisar al cliente que fue aceptado */
    }

    printf("\nServidor finalizado. Clientes atendidos: %d\n", contador);
    limpiar();
    return EXIT_SUCCESS;
}
