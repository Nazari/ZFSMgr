# `zfs allow` por el daemon

Los permisos delegados se leen y se escriben con verbos del daemon, sin shell. Antes, la
lectura de varios datasets era un guion `for … zfs allow …` por SSH; hoy no queda ningún
camino de shell para esto (ver [daemonize.md](./daemonize.md)).

## Leer

- **`--dump-zfs-allow <dataset>`**: `zfs allow <dataset>` tal cual. Es lo que usa el CLI
  (`ls +permissions`, `requests::permissionsOf`).
Cuidado al leer: `zfs allow` sobre un snapshot devuelve rc=0 y escribe el error en la salida
(medido en unib); por eso el CLI rechaza un snapshot antes de preguntar.

## Escribir

`allow` y `unallow` del CLI (`cmdPermisos`, `src/cli/shell_listing.cpp`) componen el argv de
`zfs allow`/`zfs unallow` y lo mandan con `--mutate-zfs-generic`, que solo admite las
subórdenes de su lista blanca.

## Probarlo

```sh
# en la máquina, como root:
/usr/local/libexec/zfsmgr-agent --dump-zfs-allow pool/ds1
```
