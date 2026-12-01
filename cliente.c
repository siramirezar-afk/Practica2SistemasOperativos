/*
 * cliente.c
 * ---------
 * Cliente TCP de linea de comandos para la Practica 2.
 *
 * - Recibe como parametros (o pregunta) la IP/nombre del servidor y el puerto.
 * - Crea un socket y se conecta con connect().
 * - Muestra un menu, arma la consulta segun el protocolo y la envia.
 * - Lee la respuesta del servidor linea a linea hasta la centinela "FIN".
 * - Permite varias consultas en la MISMA conexion y termina de forma
 *   controlada enviando "SALIR".
 *
 * Compilar:  gcc cliente.c -o cliente
 *
 * Uso:   ./cliente [ip_servidor] [puerto]
 *        Si no se pasan, se solicitan por teclado.
 */

#define _POSIX_C_SOURCE 200809L

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <errno.h>
#include <netdb.h>              /* getaddrinfo: acepta IP o nombre de host */
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/types.h>

#include "protocolo.h"
#include "util_red.h"

/* Lee una linea de la entrada estandar quitando el '\n'. */
static int leer_linea_stdin(char *buf, size_t tam)
{
    if (fgets(buf, (int) tam, stdin) == NULL) return -1;
    size_t n = strlen(buf);
    while (n > 0 && (buf[n - 1] == '\n' || buf[n - 1] == '\r')) buf[--n] = '\0';
    return 0;
}

/*
 * recibir_respuesta: lee lineas del servidor hasta la centinela "FIN" y las
 * imprime. Devuelve 0 si todo fue bien, -1 si se perdio la conexion.
 */
static int recibir_respuesta(int fd)
{
    char linea[TAM_LINEA];
    for (;;) {
        ssize_t r = recv_linea(fd, linea, sizeof(linea));
        if (r == 0) {
            printf("[cliente] El servidor cerro la conexion.\n");
            return -1;
        }
        if (r < 0) {
            printf("[cliente] Error de red al recibir: %s\n", strerror(errno));
            return -1;
        }
        if (strcmp(linea, RESP_FIN) == 0) break;          /* fin de respuesta */
        if (strcmp(linea, RESP_SIN_RESULTADOS) == 0) {
            printf("  (sin resultados)\n");
            continue;
        }
        printf("  %s\n", linea);
    }
    return 0;
}

static void mostrar_menu(void)
{
    printf("\n====== Consulta de peliculas ======\n");
    printf("  1) Buscar por titulo (subcadena)\n");
    printf("  2) Buscar por anio\n");
    printf("  3) Salir\n");
    printf("Opcion: ");
    fflush(stdout);
}

int main(int argc, char *argv[])
{
    char ip[256];
    char puerto_txt[32];

    /* Obtener IP y puerto por parametros o por teclado. */
    if (argc >= 2) {
        snprintf(ip, sizeof(ip), "%s", argv[1]);
    } else {
        printf("IP o nombre del servidor: ");
        fflush(stdout);
        if (leer_linea_stdin(ip, sizeof(ip)) < 0) return EXIT_FAILURE;
    }
    if (argc >= 3) {
        snprintf(puerto_txt, sizeof(puerto_txt), "%s", argv[2]);
    } else {
        printf("Puerto (enter para %d): ", PUERTO_DEFECTO);
        fflush(stdout);
        if (leer_linea_stdin(puerto_txt, sizeof(puerto_txt)) < 0) return EXIT_FAILURE;
        if (puerto_txt[0] == '\0')
            snprintf(puerto_txt, sizeof(puerto_txt), "%d", PUERTO_DEFECTO);
    }

    /* Resolver direccion: getaddrinfo acepta tanto IP (IPv4/IPv6) como
     * nombre de host, y nos da la familia/estructura correcta. */
    struct addrinfo pistas, *res, *p;
    memset(&pistas, 0, sizeof(pistas));
    pistas.ai_family   = AF_UNSPEC;      /* IPv4 o IPv6 */
    pistas.ai_socktype = SOCK_STREAM;    /* TCP */

    int rc = getaddrinfo(ip, puerto_txt, &pistas, &res);
    if (rc != 0) {
        fprintf(stderr, "[cliente] No se pudo resolver %s:%s -> %s\n",
                ip, puerto_txt, gai_strerror(rc));
        return EXIT_FAILURE;
    }

    /* 1) socket() + 2) connect(): probamos cada direccion devuelta. */
    int fd = -1;
    for (p = res; p != NULL; p = p->ai_next) {
        fd = socket(p->ai_family, p->ai_socktype, p->ai_protocol);
        if (fd < 0) continue;
        if (connect(fd, p->ai_addr, p->ai_addrlen) == 0) break;  /* conectado */
        close(fd);
        fd = -1;
    }
    freeaddrinfo(res);

    if (fd < 0) {
        fprintf(stderr, "[cliente] No se pudo conectar a %s:%s: %s\n",
                ip, puerto_txt, strerror(errno));
        return EXIT_FAILURE;
    }

    printf("[cliente] Conectado a %s:%s. Puede realizar varias consultas.\n",
           ip, puerto_txt);

    /* Bucle de consultas sobre la MISMA conexion. */
    for (;;) {
        mostrar_menu();

        char opcion[32];
        if (leer_linea_stdin(opcion, sizeof(opcion)) < 0) break;

        if (strcmp(opcion, "3") == 0) {
            /* DESCONEXION NORMAL: avisar al servidor y cerrar. */
            enviar_cadena(fd, CMD_SALIR "\n");
            printf("[cliente] Cerrando conexion...\n");
            break;
        }

        char solicitud[TAM_LINEA];
        if (strcmp(opcion, "1") == 0) {
            char valor[TAM_LINEA - 32];
            printf("Titulo a buscar: ");
            fflush(stdout);
            if (leer_linea_stdin(valor, sizeof(valor)) < 0) break;
            snprintf(solicitud, sizeof(solicitud), "%s|%s\n", CMD_TITULO, valor);
        } else if (strcmp(opcion, "2") == 0) {
            char valor[64];
            printf("Anio a buscar: ");
            fflush(stdout);
            if (leer_linea_stdin(valor, sizeof(valor)) < 0) break;
            snprintf(solicitud, sizeof(solicitud), "%s|%s\n", CMD_ANIO, valor);
        } else {
            printf("Opcion no valida.\n");
            continue;
        }

        /* Enviar la consulta y mostrar la respuesta. */
        if (enviar_cadena(fd, solicitud) < 0) {
            printf("[cliente] Error al enviar. Se perdio la conexion.\n");
            break;
        }
        printf("Resultados:\n");
        if (recibir_respuesta(fd) < 0) break;
    }

    close(fd);
    printf("[cliente] Conexion finalizada.\n");
    return 0;
}
