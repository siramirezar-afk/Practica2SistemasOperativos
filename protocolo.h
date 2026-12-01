/*
 * protocolo.h
 * -----------
 * Definiciones compartidas por el cliente y el servidor:
 * el protocolo de aplicacion sobre TCP y constantes comunes.
 *
 * PROTOCOLO (texto, orientado a lineas, terminador '\n'):
 *
 *   El cliente envia UNA linea por solicitud, con el formato:
 *
 *     BUSCAR_TITULO|<subcadena>\n     -> buscar peliculas cuyo titulo
 *                                        contenga <subcadena> (sin importar
 *                                        mayusculas/minusculas)
 *
 *     BUSCAR_ANIO|<anio>\n            -> buscar peliculas de ese anio exacto
 *
 *     SALIR\n                         -> el cliente pide terminar la conexion
 *
 *   El servidor responde con una o varias lineas de datos y SIEMPRE
 *   termina la respuesta con una linea centinela:
 *
 *     <linea de resultado>\n
 *     <linea de resultado>\n
 *     ...
 *     FIN\n                           -> marca el final de la respuesta
 *
 *   Si no hay coincidencias, el servidor envia:
 *
 *     SIN_RESULTADOS\n
 *     FIN\n
 *
 * Como TCP es un flujo de bytes, NO se asume que un send() del emisor
 * corresponda a un unico recv() del receptor. Por eso ambos lados leen
 * byte a byte / por bloques hasta encontrar el '\n' que delimita cada
 * linea (ver recv_linea() en util_red.h).
 */

#ifndef PROTOCOLO_H
#define PROTOCOLO_H

#define PUERTO_DEFECTO   5050     /* puerto por defecto del servidor */
#define TAM_LINEA        4096     /* tamanio maximo de una linea de protocolo */
#define BACKLOG          16       /* conexiones pendientes en listen() */

/* Comandos que envia el cliente */
#define CMD_TITULO   "BUSCAR_TITULO"
#define CMD_ANIO     "BUSCAR_ANIO"
#define CMD_SALIR    "SALIR"

/* Respuestas especiales del servidor */
#define RESP_FIN            "FIN"
#define RESP_SIN_RESULTADOS "SIN_RESULTADOS"

#endif /* PROTOCOLO_H */
