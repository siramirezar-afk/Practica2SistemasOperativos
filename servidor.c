/*
 * servidor.c
 * ----------
 * Servidor TCP concurrente para la Practica 2 de Sistemas Operativos.
 *
 * - El hilo principal crea el socket de escucha (socket/bind/listen) y
 *   entra en un bucle de accept().
 * - Por cada cliente aceptado crea un hilo POSIX (pthread_create) que lo
 *   atiende de forma independiente; el hilo se separa con pthread_detach()
 *   para que sus recursos se liberen solos al terminar.
 * - Cada hilo abre el CSV, lo recorre secuencialmente desde disco (el
 *   dataset NO se carga completo en memoria) para resolver cada consulta.
 * - El servidor nunca termina por culpa de la desconexion de un cliente.
 *
 * Compilar con soporte de hilos:  gcc servidor.c -o servidor -pthread
 *
 * Uso:   ./servidor [puerto] [archivo_csv]
 *        puerto      por defecto 5050
 *        archivo_csv por defecto peliculas.csv
 */

#define _GNU_SOURCE        /* para strcasestr() */
#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>      /* strcasecmp, strcasestr */
#include <unistd.h>
#include <errno.h>
#include <signal.h>
#include <ctype.h>
#include <pthread.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>

#include "protocolo.h"
#include "util_red.h"

/* Ruta del CSV. Es de solo lectura, asi que los hilos pueden compartirla
 * sin problemas de concurrencia (cada hilo abre su propio FILE*). */
static const char *g_ruta_csv = "peliculas.csv";

/* Contador de clientes conectados. Es informacion COMPARTIDA y modificable,
 * por eso se protege con un mutex para evitar condiciones de carrera. */
static int g_num_clientes = 0;
static pthread_mutex_t g_mutex_contador = PTHREAD_MUTEX_INITIALIZER;

/* Argumentos que el hilo principal pasa a cada hilo de atencion. */
typedef struct {
    int  fd;                 /* descriptor del socket del cliente */
    char ip[INET6_ADDRSTRLEN];
    int  puerto_cliente;
} arg_cliente_t;

/* ------------------------------------------------------------------ */
/* Utilidades de parseo del CSV                                        */
/* ------------------------------------------------------------------ */

/*
 * campo_csv: devuelve en 'destino' el campo numero 'indice' (base 0) de la
 * linea CSV 'linea'. Asume campos separados por comas y SIN comas internas
 * (suficiente para este dataset de ejemplo).
 */
static void campo_csv(const char *linea, int indice, char *destino, size_t tam)
{
    int campo = 0;
    size_t j = 0;
    destino[0] = '\0';
    for (size_t i = 0; linea[i] != '\0'; i++) {
        if (linea[i] == ',') {
            if (campo == indice) { destino[j] = '\0'; return; }
            campo++;
            j = 0;
            continue;
        }
        if (campo == indice && j + 1 < tam) {
            destino[j++] = linea[i];
        }
    }
    if (campo == indice) destino[j] = '\0';
}

/* Quita el salto de linea final de una cadena leida con fgets(). */
static void quitar_salto(char *s)
{
    size_t n = strlen(s);
    while (n > 0 && (s[n - 1] == '\n' || s[n - 1] == '\r')) s[--n] = '\0';
}

/* ------------------------------------------------------------------ */
/* Resolucion de consultas sobre el CSV                                */
/* ------------------------------------------------------------------ */
/*
 * Formato del CSV (ver peliculas.csv):
 *   id,titulo,anio,genero,director
 *
 * Criterio 1: BUSCAR_TITULO -> titulo contiene la subcadena (ignora caso).
 * Criterio 2: BUSCAR_ANIO   -> anio coincide exactamente.
 *
 * Cada coincidencia se envia al cliente como una linea legible terminada
 * en '\n'. Al final se envia la linea centinela "FIN".
 */
static int resolver_consulta(int fd, const char *comando, const char *valor)
{
    FILE *f = fopen(g_ruta_csv, "r");   /* se abre y se lee desde DISCO */
    if (!f) {
        enviar_cadena(fd, "ERROR|No se pudo abrir el dataset en el servidor\n");
        enviar_cadena(fd, RESP_FIN "\n");
        return 0;
    }

    char linea[TAM_LINEA];
    char id[64], titulo[512], anio[32], genero[128], director[256];
    int primera = 1;        /* para saltar la cabecera del CSV */
    int encontrados = 0;

    while (fgets(linea, sizeof(linea), f) != NULL) {
        quitar_salto(linea);
        if (primera) { primera = 0; continue; }   /* cabecera */
        if (linea[0] == '\0') continue;

        campo_csv(linea, 0, id,       sizeof(id));
        campo_csv(linea, 1, titulo,   sizeof(titulo));
        campo_csv(linea, 2, anio,     sizeof(anio));
        campo_csv(linea, 3, genero,   sizeof(genero));
        campo_csv(linea, 4, director, sizeof(director));

        int coincide = 0;
        if (strcmp(comando, CMD_TITULO) == 0) {
            if (valor[0] != '\0' && strcasestr(titulo, valor) != NULL)
                coincide = 1;
        } else if (strcmp(comando, CMD_ANIO) == 0) {
            if (strcmp(anio, valor) == 0)
                coincide = 1;
        }

        if (coincide) {
            char salida[TAM_LINEA];
            snprintf(salida, sizeof(salida),
                     "[%s] %s (%s) - %s - dir. %s\n",
                     id, titulo, anio, genero, director);
            if (enviar_cadena(fd, salida) < 0) { fclose(f); return -1; }
            encontrados++;
        }
    }
    fclose(f);

    if (encontrados == 0) {
        if (enviar_cadena(fd, RESP_SIN_RESULTADOS "\n") < 0) return -1;
    }
    if (enviar_cadena(fd, RESP_FIN "\n") < 0) return -1;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Hilo de atencion por cliente                                        */
/* ------------------------------------------------------------------ */
static void *atender_cliente(void *arg)
{
    arg_cliente_t *info = (arg_cliente_t *) arg;
    int fd = info->fd;

    /* Seccion critica: actualizar el contador compartido. */
    pthread_mutex_lock(&g_mutex_contador);
    g_num_clientes++;
    int total = g_num_clientes;
    pthread_mutex_unlock(&g_mutex_contador);

    printf("[servidor] Cliente conectado %s:%d (fd=%d). Clientes activos: %d. "
           "Hilo=%lu\n",
           info->ip, info->puerto_cliente, fd, total,
           (unsigned long) pthread_self());
    fflush(stdout);

    char linea[TAM_LINEA];
    for (;;) {
        ssize_t r = recv_linea(fd, linea, sizeof(linea));

        if (r == 0) {
            /* DESCONEXION REMOTA: recv() devolvio 0 -> el cliente cerro. */
            printf("[servidor] Cliente %s:%d cerro la conexion (recv=0).\n",
                   info->ip, info->puerto_cliente);
            break;
        }
        if (r < 0) {
            /* DESCONEXION INESPERADA / error de socket. El servidor NO cae,
             * solo termina este hilo. */
            printf("[servidor] Error de red con %s:%d: %s. Cierro el hilo.\n",
                   info->ip, info->puerto_cliente, strerror(errno));
            break;
        }

        /* Separar comando y valor: "COMANDO|valor" */
        char comando[64] = {0};
        char valor[TAM_LINEA] = {0};
        char *barra = strchr(linea, '|');
        if (barra) {
            size_t n = (size_t)(barra - linea);
            if (n >= sizeof(comando)) n = sizeof(comando) - 1;
            memcpy(comando, linea, n);
            comando[n] = '\0';
            snprintf(valor, sizeof(valor), "%s", barra + 1);
        } else {
            snprintf(comando, sizeof(comando), "%.*s",
                     (int)(sizeof(comando) - 1), linea);
        }

        /* DESCONEXION NORMAL: el cliente pide terminar. */
        if (strcmp(comando, CMD_SALIR) == 0) {
            printf("[servidor] Cliente %s:%d solicito SALIR.\n",
                   info->ip, info->puerto_cliente);
            break;
        }

        if (strcmp(comando, CMD_TITULO) == 0 ||
            strcmp(comando, CMD_ANIO)   == 0) {
            if (resolver_consulta(fd, comando, valor) < 0) {
                printf("[servidor] Fallo al responder a %s:%d. Cierro el hilo.\n",
                       info->ip, info->puerto_cliente);
                break;
            }
        } else {
            /* Comando desconocido: respondemos y seguimos atendiendo. */
            enviar_cadena(fd, "ERROR|Comando no reconocido\n");
            enviar_cadena(fd, RESP_FIN "\n");
        }
    }

    /* Cierre controlado: cerramos SOLO el socket de este cliente. El socket
     * de escucha del servidor permanece abierto en el hilo principal. */
    close(fd);

    pthread_mutex_lock(&g_mutex_contador);
    g_num_clientes--;
    int restantes = g_num_clientes;
    pthread_mutex_unlock(&g_mutex_contador);

    printf("[servidor] Fin de atencion a %s:%d. Clientes activos: %d.\n",
           info->ip, info->puerto_cliente, restantes);
    fflush(stdout);

    free(info);                 /* liberar la memoria dinamica del argumento */
    return NULL;
}

/* ------------------------------------------------------------------ */
/* Programa principal (hilo principal)                                 */
/* ------------------------------------------------------------------ */
int main(int argc, char *argv[])
{
    int puerto = PUERTO_DEFECTO;
    if (argc >= 2) puerto = atoi(argv[1]);
    if (argc >= 3) g_ruta_csv = argv[2];

    /* Ignorar SIGPIPE: si escribimos en un socket que el cliente ya cerro,
     * send() devolvera EPIPE en vez de matar el proceso con una senal. */
    signal(SIGPIPE, SIG_IGN);

    /* 1) socket(): crear el descriptor del socket de escucha (IPv4, TCP). */
    int fd_escucha = socket(AF_INET, SOCK_STREAM, 0);
    if (fd_escucha < 0) { perror("socket"); exit(EXIT_FAILURE); }

    /* Permitir reutilizar el puerto inmediatamente tras reiniciar. */
    int opt = 1;
    setsockopt(fd_escucha, SOL_SOCKET, SO_REUSEADDR, &opt, sizeof(opt));

    /* 2) bind(): asociar el socket a una direccion IP local y un puerto. */
    struct sockaddr_in direccion;
    memset(&direccion, 0, sizeof(direccion));
    direccion.sin_family      = AF_INET;
    direccion.sin_addr.s_addr = htonl(INADDR_ANY);   /* todas las interfaces */
    direccion.sin_port        = htons((uint16_t) puerto);

    if (bind(fd_escucha, (struct sockaddr *) &direccion, sizeof(direccion)) < 0) {
        perror("bind");
        close(fd_escucha);
        exit(EXIT_FAILURE);
    }

    /* 3) listen(): poner el socket en modo pasivo (de escucha). */
    if (listen(fd_escucha, BACKLOG) < 0) {
        perror("listen");
        close(fd_escucha);
        exit(EXIT_FAILURE);
    }

    printf("[servidor] Escuchando en el puerto %d, dataset '%s'.\n",
           puerto, g_ruta_csv);
    printf("[servidor] Esperando conexiones (accept bloquea aqui)...\n");
    fflush(stdout);

    /* 4) Bucle principal: accept() + pthread_create() por cada cliente. */
    for (;;) {
        struct sockaddr_in dir_cliente;
        socklen_t len = sizeof(dir_cliente);

        /* accept() BLOQUEA el hilo principal hasta que llega una conexion. */
        int fd_cliente = accept(fd_escucha,
                                (struct sockaddr *) &dir_cliente, &len);
        if (fd_cliente < 0) {
            if (errno == EINTR) continue;
            perror("accept");
            continue;               /* un accept fallido no tumba el servidor */
        }

        /* Preparar el argumento del hilo (memoria dinamica, liberada por el
         * propio hilo al terminar). */
        arg_cliente_t *info = malloc(sizeof(arg_cliente_t));
        if (!info) {
            perror("malloc");
            close(fd_cliente);
            continue;
        }
        info->fd = fd_cliente;
        info->puerto_cliente = ntohs(dir_cliente.sin_port);
        inet_ntop(AF_INET, &dir_cliente.sin_addr, info->ip, sizeof(info->ip));

        /* Crear el hilo de atencion para ESTE cliente. */
        pthread_t hilo;
        if (pthread_create(&hilo, NULL, atender_cliente, info) != 0) {
            perror("pthread_create");
            close(fd_cliente);
            free(info);
            continue;
        }

        /* Separar el hilo: no haremos pthread_join(); al terminar liberara
         * sus recursos automaticamente. El hilo principal vuelve a accept(). */
        pthread_detach(hilo);
    }

    /* Nunca se alcanza en el uso normal; se deja por completitud. */
    close(fd_escucha);
    return 0;
}
