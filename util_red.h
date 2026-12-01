/*
 * util_red.h
 * ----------
 * Funciones auxiliares de entrada/salida sobre sockets TCP, compartidas
 * por el cliente y el servidor.
 *
 * El punto clave de estas funciones es tratar correctamente a TCP como
 * un FLUJO DE BYTES:
 *   - enviar_todo():  un solo send() puede escribir menos bytes de los
 *                     pedidos, asi que se repite hasta enviar todo.
 *   - recv_linea():   un solo recv() puede devolver menos de una linea, o
 *                     varias lineas juntas, asi que se lee hasta encontrar
 *                     el delimitador '\n'.
 */

#ifndef UTIL_RED_H
#define UTIL_RED_H

#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <sys/socket.h>

/*
 * enviar_todo: envia exactamente 'n' bytes de 'buf' por el socket 'fd'.
 * Reintenta mientras send() escriba menos de lo pedido o sea interrumpido
 * por una senal (EINTR).
 * Devuelve 0 si envio todo, -1 si hubo error.
 */
static int enviar_todo(int fd, const char *buf, size_t n)
{
    size_t enviados = 0;
    while (enviados < n) {
        ssize_t r = send(fd, buf + enviados, n - enviados, 0);
        if (r < 0) {
            if (errno == EINTR) continue;   /* interrumpido por senal: reintentar */
            return -1;                      /* error real de red */
        }
        if (r == 0) return -1;              /* conexion cerrada inesperadamente */
        enviados += (size_t) r;
    }
    return 0;
}

/*
 * enviar_cadena: envia una cadena terminada en '\0' (sin incluir el '\0').
 */
static int enviar_cadena(int fd, const char *s)
{
    return enviar_todo(fd, s, strlen(s));
}

/*
 * recv_linea: lee del socket 'fd' hasta encontrar un '\n' o hasta llenar
 * el buffer. Guarda la linea (SIN el '\n') terminada en '\0' en 'buf'.
 *
 * Devuelve:
 *    > 0  : numero de bytes guardados en la linea (puede ser 0 si la linea
 *           venia vacia), linea leida con exito.
 *      0  : el otro extremo cerro la conexion (recv() devolvio 0) antes de
 *           completar una linea -> desconexion remota.
 *     -1  : error de socket.
 *
 * Lee byte a byte: es simple y correcto para un protocolo de lineas.
 * (Para alto rendimiento se usaria un buffer interno, pero aqui prima la
 * claridad para poder explicarlo.)
 */
static ssize_t recv_linea(int fd, char *buf, size_t tam)
{
    size_t i = 0;
    while (i + 1 < tam) {
        char c;
        ssize_t r = recv(fd, &c, 1, 0);
        if (r < 0) {
            if (errno == EINTR) continue;   /* senal: reintentar */
            return -1;                      /* error de socket */
        }
        if (r == 0) {
            /* El par cerro la conexion. Si ya habia leido algo, lo
             * devolvemos como linea; si no, informamos cierre (0). */
            if (i == 0) return 0;
            break;
        }
        if (c == '\n') break;               /* fin de linea */
        if (c == '\r') continue;            /* tolerar CRLF */
        buf[i++] = c;
    }
    buf[i] = '\0';
    return (ssize_t) i;
}

#endif /* UTIL_RED_H */
