#!/bin/bash
#
# generar_dataset.sh
# ------------------
# Genera un CSV grande (peliculas_grande.csv) a partir de la base
# peliculas.csv, replicando sus filas con ids renumerados.
#
# Objetivo: tener un archivo lo bastante grande como para que sea
# observable la diferencia entre leer desde DISCO y tener los datos en
# memoria (requisito del punto 7 de la practica).
#
# Uso:   ./generar_dataset.sh [copias]
#        copias = cuantas veces se replica la base (por defecto 20000,
#                 ~1 millon de filas, decenas de MB).

set -euo pipefail

COPIAS="${1:-20000}"
BASE="peliculas.csv"
SALIDA="peliculas_grande.csv"

if [ ! -f "$BASE" ]; then
    echo "No se encontro $BASE" >&2
    exit 1
fi

# Cabecera
head -n 1 "$BASE" > "$SALIDA"

# Cuerpo (sin cabecera)
CUERPO="$(tail -n +2 "$BASE")"
FILAS_BASE="$(printf '%s\n' "$CUERPO" | wc -l)"

echo "Generando $SALIDA con $COPIAS copias de $FILAS_BASE filas..."

id=1
for ((c = 0; c < COPIAS; c++)); do
    while IFS= read -r fila; do
        # Reemplaza el primer campo (id) por un id global incremental.
        resto="${fila#*,}"
        echo "${id},${resto}"
        id=$((id + 1))
    done <<< "$CUERPO"
done >> "$SALIDA"

echo "Listo: $SALIDA"
ls -lh "$SALIDA"
wc -l "$SALIDA"
