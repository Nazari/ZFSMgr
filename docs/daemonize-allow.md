# `zfs allow` por el daemon

Los permisos delegados se leen y se escriben con verbos del daemon, sin shell. Antes, la
lectura de varios datasets era un guion `for … zfs allow …` por SSH; hoy no queda ningún
camino de shell para esto (ver [daemonize.md](./daemonize.md)).

## Leer

- **`--dump-zfs-allow <dataset>`**: `zfs allow <dataset>` tal cual. Es lo que usa el CLI
  (`ls +permissions`, `requests::permissionsOf`).
- **`--dump-zfs-allow-batch <ds1> [ds2 …]`**: varios de una vez. Por cada dataset, en orden:

  ```
  __ZFSMGR_ALLOW_BEGIN__ <dataset>
  <salida de zfs allow, y su stderr detrás>
  __ZFSMGR_ALLOW_RC__ <dataset> <rc>
  __ZFSMGR_ALLOW_END__ <dataset>
  ```

  El rc del verbo es 0, o el último rc distinto de 0 de un dataset; sin datasets, rc=2
  (`usage`). Cada dataset llega como un argumento aparte, así que un nombre con espacios no
  necesita comillas. `requests::permissionsOfMany` compone la petición, pero hoy ningún cliente
  la usa: era la interfaz Qt, ya borrada.

Cuidado al leer: `zfs allow` sobre un snapshot devuelve rc=0 y escribe el error en la salida
(medido en unib); por eso el CLI rechaza un snapshot antes de preguntar.

## Escribir

`allow` y `unallow` del CLI (`cmdPermisos`, `src/cli/shell_listing.cpp`) componen el argv de
`zfs allow`/`zfs unallow` y lo mandan con `--mutate-zfs-generic`, que solo admite las
subórdenes de su lista blanca. El daemon tiene además `--mutate-zfs-allow-batch <carga-b64>`,
varios cambios de una vez; `requests::permissionsBatch` y `zfsallow.cpp` (`argvAllow`, …) lo
preparan, pero hoy ningún cliente los usa.

## Probarlo

```sh
# en la máquina, como root:
/usr/local/libexec/zfsmgr-agent --dump-zfs-allow-batch pool/ds1 pool/ds2
```
