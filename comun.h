#ifndef COMUN_H
#define COMUN_H

#include <sys/types.h>

/* Semaforos con nombre: los pueden abrir procesos NO emparentados */
#define SEM_MUTEX      "/pa_sem_mutex"      /* Solo un cliente se atiende a la vez        */
#define SEM_SOLICITUD  "/pa_sem_solicitud"  /* Cliente -> servidor: quiero conectarme     */
#define SEM_ACEPTADO   "/pa_sem_aceptado"   /* Servidor -> cliente: conexion aceptada     */
#define SEM_DATO_LISTO "/pa_sem_dato_listo" /* Cliente -> hilo: la frase ya esta en la MC */
#define SEM_RECIBIDO   "/pa_sem_recibido"   /* Hilo -> cliente: frase recibida            */

/* Memoria compartida */
#define SHM_NOMBRE     "/pa_shm_frases"

/* Archivo donde se guardan las frases */
#define ARCHIVO_FRASES "frases"

#define TAM_FRASE      512   /* Tamano maximo de la frase (incluye '\0') */
#define NUM_PALABRAS   10    /* La frase debe tener exactamente 10 palabras */
#define TIEMPO_ESPERA  5     /* Segundos de espera maxima entre cliente y servidor */

/* Estructura que se coloca en la memoria compartida */
typedef struct {
    pid_t pid_cliente;
    char  frase[TAM_FRASE];
} MemoriaCompartida;

#endif