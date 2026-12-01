# Práctica 2 — Sockets, hilos y comunicación cliente-servidor en Linux

**Sistemas Operativos — Ingeniería de Sistemas — Universidad Nacional de Colombia**

Servidor TCP concurrente (un hilo POSIX por cliente) que resuelve consultas sobre
un dataset CSV de películas, y un cliente de línea de comandos que se conecta por
TCP, envía consultas y muestra los resultados.

---

## 1. Descripción del dataset

Archivo CSV con una película por fila. Columnas:

```
id,titulo,anio,genero,director
```

- **`peliculas.csv`**: dataset base con 50 películas (legible, para pruebas rápidas).
- **`peliculas_grande.csv`**: versión grande (~1.000.000 de filas, ~51 MB) generada con
  `make dataset`. Sirve para comprobar que el servidor **lee desde disco** y no carga
  todo el archivo en memoria (ver sección 8).

El dataset se usa solo como carga de trabajo; la búsqueda es **secuencial** sobre el
archivo (no hay tablas hash, árboles ni índices), tal como permite el enunciado.

---

## 2. Criterios de búsqueda

El menú del cliente ofrece dos criterios relevantes:

1. **Por título** (`BUSCAR_TITULO`): devuelve las películas cuyo título **contiene** la
   subcadena indicada, sin distinguir mayúsculas/minúsculas (usa `strcasestr`).
2. **Por año** (`BUSCAR_ANIO`): devuelve las películas cuyo año coincide exactamente.

Si no hay coincidencias, el servidor lo informa explícitamente (`SIN_RESULTADOS`).

---

## 3. Compilación

Requisitos: `gcc` y `make` en Linux.

```bash
make            # compila 'servidor' (con -pthread) y 'cliente'
make dataset    # genera peliculas_grande.csv (~51 MB)
make clean      # borra los ejecutables
```

Se generan **dos ejecutables separados**: `servidor` y `cliente`. El servidor se
enlaza con soporte de hilos POSIX (`-pthread`).

---

## 4. Ejecución

> **Importante:** cliente y servidor deben ejecutarse en **dos computadores
> diferentes** conectados por red IP. Abajo se muestra con IP de ejemplo.

**En el computador servidor:**

```bash
./servidor [puerto] [archivo_csv]
# Ejemplos:
./servidor                        # puerto 5050, dataset peliculas.csv
./servidor 5050 peliculas.csv
./servidor 5050 peliculas_grande.csv
```

**En el computador cliente** (reemplaza la IP por la del servidor):

```bash
./cliente [ip_servidor] [puerto]
# Ejemplos:
./cliente 192.168.1.20 5050
./cliente                         # pregunta IP y puerto por teclado
```

Averiguar la IP del servidor: `ip addr` o `hostname -I`.
Comprobar conectividad desde el cliente: `ping <ip_servidor>`.

---

## 5. Dirección y puerto

- **Dirección:** el servidor hace `bind` a `INADDR_ANY` (todas las interfaces), por lo
  que acepta conexiones por cualquier IP del equipo. El cliente indica la IP o nombre
  del servidor (resuelto con `getaddrinfo`, admite IPv4, IPv6 o nombre de host).
- **Puerto por defecto:** `5050` (configurable por parámetro, definido en `protocolo.h`).

---

## 6. Protocolo de comunicación

Protocolo de **texto orientado a líneas**; cada mensaje termina en `\n`.

**Solicitudes (cliente → servidor):**

| Mensaje                       | Significado                                   |
|-------------------------------|-----------------------------------------------|
| `BUSCAR_TITULO|<subcadena>\n` | Buscar por título que contenga `<subcadena>`  |
| `BUSCAR_ANIO|<anio>\n`        | Buscar por año exacto                         |
| `SALIR\n`                     | Terminar la conexión de forma controlada      |

**Respuestas (servidor → cliente):**

- Una línea por cada registro coincidente:
  `[id] titulo (anio) - genero - dir. director\n`
- Si no hay coincidencias: `SIN_RESULTADOS\n`
- **Siempre** termina con una línea centinela: `FIN\n`

**TCP es un flujo de bytes.** El protocolo no asume que un `send()` corresponda a un
único `recv()`. Por eso ambos extremos usan `recv_linea()` (en `util_red.h`), que lee
hasta encontrar `\n`, y `enviar_todo()`, que repite `send()` hasta enviar todos los
bytes. La centinela `FIN` permite al cliente saber cuándo terminó una respuesta de
varias líneas.

Para **modificar el protocolo** (lo piden en la sustentación) basta con editar
`protocolo.h` (p. ej. cambiar `|` por otro separador, o `FIN` por otra palabra) y
recompilar ambos programas.

---

## 7. Estrategia de creación y finalización de hilos

- El **hilo principal** del servidor crea el socket de escucha
  (`socket` → `bind` → `listen`) y entra en un bucle de `accept()`.
- Por **cada cliente aceptado** se reserva un `arg_cliente_t` con `malloc` y se crea un
  hilo con `pthread_create()` que ejecuta `atender_cliente()`.
- Cada hilo se marca con **`pthread_detach()`**: no se hace `pthread_join()`, de modo
  que al terminar libera sus recursos automáticamente (no quedan hilos *zombie*). El
  hilo principal vuelve de inmediato a `accept()` para aceptar nuevos clientes.
- Al finalizar la atención, el hilo **cierra solo el socket de su cliente** (`close(fd)`)
  y **libera** la memoria dinámica de su argumento (`free(info)`). El socket de escucha
  permanece abierto en el hilo principal.
- **Recursos compartidos:** el CSV es de solo lectura (cada hilo abre su propio `FILE*`,
  sin conflicto). El único dato compartido modificable es el contador de clientes
  (`g_num_clientes`), protegido con un **mutex** (`pthread_mutex_t`) para evitar
  condiciones de carrera.

---

## 8. Acceso al dataset y uso de memoria

El CSV **no se carga completo en memoria**. Cada hilo abre el archivo con `fopen()` y lo
recorre línea por línea con `fgets()` desde disco para resolver cada consulta.

Comprobación real con el dataset grande (51 MB) y un cliente conectado:

```
/proc/<pid>/status:
  Threads:  2
  VmRSS:    268 kB      <-- memoria residente diminuta frente a los 51 MB del CSV
```

La memoria residente (`VmRSS`) es de cientos de KB aunque el archivo pese 51 MB:
confirma que los datos están **en disco**, no cargados en memoria.

---

## 9. Manejo de desconexiones y errores

El servidor reconoce y maneja las tres situaciones exigidas:

1. **Desconexión normal:** el cliente envía `SALIR` y cierra. El hilo lo detecta y
   termina de forma controlada.
2. **Desconexión remota:** `recv()` devuelve `0` (el cliente cerró su socket). En
   `recv_linea()` esto se traduce en retorno `0`; el hilo cierra y termina.
3. **Desconexión inesperada / error:** el cliente muere de golpe, se pierde la red o
   falla el socket. `recv()`/`send()` devuelven `< 0`; el hilo registra el error, cierra
   su socket y termina. **El servidor sigue atendiendo a los demás clientes.**

Otras medidas:
- Se ignora `SIGPIPE` (`signal(SIGPIPE, SIG_IGN)`) para que escribir en un socket
  cerrado devuelva error en vez de matar el proceso.
- Se comprueban los valores de retorno de `socket`, `bind`, `listen`, `accept`,
  `connect`, `send`, `recv` y `close`.
- Un `accept()` fallido no tumba el servidor: se registra y se continúa.

Prueba realizada: se mató un cliente con `kill -9` (desconexión abrupta) mientras otro
seguía conectado; el servidor detectó `recv=0`, cerró ese hilo y continuó respondiendo
a nuevas conexiones con normalidad.

---

## 10. Observaciones con herramientas de Linux

> Las siguientes observaciones se tomaron durante una ejecución real del servidor
> atendiendo a un cliente conectado.

### Observación 1 — Hilos del servidor (`ps` y `/proc`)

Con un cliente conectado, el proceso servidor tiene **dos hilos**: el principal
(bloqueado en `accept`) y el de atención del cliente.

```
$ ps -o pid,ppid,lwp,nlwp,stat,comm -L -p <pid>
    PID    PPID     LWP NLWP STAT COMMAND
    <pid>  ...      <t1>    2 Sl   servidor      <- hilo principal
    <pid>  ...      <t2>    2 Sl   servidor      <- hilo de atención del cliente

$ grep -E 'State|Threads' /proc/<pid>/status
State:    S (sleeping)      <- bloqueado esperando datos / conexiones
Threads:  2
```

`NLWP=2` y `Threads: 2` confirman la concurrencia por hilos. El estado `S`/`Sl`
(*sleeping*) corresponde a los hilos bloqueados en `accept()` (principal) y en `recv()`
(hilo del cliente) mientras no llegan datos.

### Observación 2 — Un socket es un descriptor de archivo (`/proc/<pid>/fd`)

```
$ ls -l /proc/<pid>/fd
... 0 -> /dev/null
... 1 -> ...
... 2 -> ...
... 3 -> socket:[2134255]   <- socket de ESCUCHA (listen)
... 4 -> socket:[2134256]   <- socket del CLIENTE conectado
```

En Linux un socket es un descriptor de archivo más: `fd 3` es el socket de escucha y
`fd 4` el del cliente aceptado. Al desconectarse el cliente, su `fd 4` desaparece de
esta lista (el hilo hizo `close`).

### Herramientas adicionales sugeridas para la sustentación

En una máquina con las herramientas instaladas (pueden no estar en todos los equipos):

- **Llamadas al sistema con `strace`:**
  ```bash
  strace -f -e trace=network,accept,recv,send ./servidor 5050 peliculas.csv
  ```
  Se observa la secuencia `socket → bind → listen → accept` (bloqueado) y, al conectar
  un cliente, `clone` (creación del hilo) seguido de `recv`/`send` en el hilo de atención.

- **Sockets abiertos con `ss`:**
  ```bash
  ss -tanp | grep <puerto>
  ```
  Muestra el socket en estado `LISTEN` y una entrada `ESTAB` por cada cliente conectado.

- **Descriptores con `lsof`:**
  ```bash
  lsof -p <pid>
  ```
  Lista el CSV abierto y los sockets del servidor.

- **Relación de procesos:** `pstree -p <pid>` y `ps -ef`.
- **Consumo de recursos:** `top -H -p <pid>` (vista por hilo).

---

## 11. Estructura del proyecto

```
.
├── servidor.c          # servidor TCP concurrente (un hilo por cliente)
├── cliente.c           # cliente CLI
├── protocolo.h         # protocolo y constantes compartidas
├── util_red.h          # E/S sobre sockets (enviar_todo, recv_linea)
├── peliculas.csv       # dataset base (50 filas)
├── generar_dataset.sh  # genera el dataset grande
├── Makefile            # compila ambos ejecutables (servidor con -pthread)
├── .gitignore
└── LEEME.md            # este archivo
```

---

## 12. Uso de herramientas de IA

Se utilizó un asistente de IA como apoyo para redactar el código base del cliente y el
servidor, el `Makefile` y esta documentación, y para revisar el manejo de sockets,
hilos y desconexiones. Todo el código fue probado localmente (compilación sin
advertencias y pruebas de concurrencia y desconexión). Cada integrante del grupo debe
comprender y poder modificar el código entregado, conforme a las reglas del curso.
