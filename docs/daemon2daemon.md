# Transferencias daemon-a-daemon y trabajos del daemon

## Qué resuelve

Una transferencia (`send`, la copia de ficheros entre máquinas, una nivelación o una traída del
GSA) no pasa por el ordenador del cliente ni depende de él: los datos van directamente de un
daemon (`zfsmgr-agent`) al otro, y el envío es un **trabajo** del daemon emisor. El cliente puede
cerrarse; al volver, `jobs` / `job <id>` en el CLI —o la página *Trabajos* de la interfaz, que
ejecuta esas mismas órdenes— enseñan los trabajos en curso y los terminados, y `job cancel <id>`
los para.

## El flujo de un `send`

Lo monta el cliente (`src/commands/transfer.cpp`, `launchJob` / `lanzaFlujo`) en tres pasos:

1. **El destino escucha**: `--zfs-recv-listen <dataset> [force=1 [noschedule]]` (o
   `--file-recv-listen <fichero> [sobrescribir=1 [gzip|lz4|zstd[:nivel]]]` si el destino es un
   fichero de flujo, o `--tree-recv-listen <dir>` para un árbol de ficheros). Contesta
   `PORT=<n>` y `TOKEN=<testigo>`: un puerto de transferencia y un testigo de un solo uso.
2. **A qué dirección conecta el origen**: el `host` del destino; `127.0.0.1` si las dos
   puntas son la misma conexión; y si el destino es la conexión local del cliente, se pregunta
   al origen con qué dirección ve al cliente (`howTheSourceSeesMe`).
3. **El origen envía**: `--zfs-send-to-peer-async <snap> <host> <puerto> <testigo> [<base>
   [<banderas> [<testigo de reanudación>]]]` (o `--file-send-to-peer-async <fichero> <host>
   <puerto> <testigo>` si el origen es un fichero). Contesta `JOB_ID=<id>` y `STATE=running`.
   En la misma conexión lo lanza el mismo daemon.

Antes de aceptar el trabajo, `--zfs-send-to-peer-async` rechaza lo que fallaría al instante:
banderas de `zfs send` no admitidas (`send_flag_not_allowed`), `-n` (`send_dry_run_not_transfer`:
un ensayo no es una transferencia; `send -n` del CLI usa `--zfs-send-dry-run`) y un snapshot o
bookmark que no existe (`snapshot_not_found`). Con testigo de reanudación se usa `zfs send -t`
y snapshot, base y banderas se ignoran.

**El veredicto del receptor.** El trabajo es del emisor, pero no se da por bueno al mandar el
último byte: el receptor devuelve por el mismo socket `RC=<n>` (y `ERR=<motivo>` si falló), y
el emisor lo espera. Un receptor que cierra sin decirlo es un fallo (`src/daemon/transfer.cpp`,
`informaAlEmisor`).

Los sockets de transferencia se abren con plazo (un `connect` a una dirección que no contesta
no deja el trabajo «running» a 0 bytes) y con `CLOEXEC`, para que el `zfs send` hijo no herede
el socket y el receptor vea el fin de los datos.

## Registro de trabajos

`DaemonJob` (`src/daemon/agent_internal.h`): id, tipo, qué se envía y a dónde, testigo,
estado (`queued`, `running`, `done`, `failed`, `cancelled`), bytes, ritmo, tiempo, fechas de
inicio y fin, el error como código (`ERROR_CODE`/`ERROR_ARGS`, que el CLI redacta en su idioma;
ver `base/agentmsg`), las últimas líneas de avance y una descripción legible.

Tipos: `send-to-peer`, `file-to-peer`, `mutation` (una orden encolada con `--job-submit`),
`gsa-level` y `gsa-pull` (los del planificador, ver
[diseno_y_funcionamiento_gsa.md](./diseno_y_funcionamiento_gsa.md)).

**Persistencia** (`src/daemon/serve.cpp`): `persistJobsLocked()` escribe el registro en
`/var/lib/zfsmgr/jobs.json` (`C:\ProgramData\ZFSMgr\agent\jobs.json` en Windows) y guarda como
mucho 20; sobrando, quita primero los terminados más antiguos, nunca uno en cola o en marcha.
`loadPersistedJobsAtStartup()` lo lee al arrancar con el analizador JSON de la capa base; un
trabajo que estaba `running` pasa a `failed`: el daemon se reinició a mitad.

## Verbos de trabajos

Los atiende el propio daemon (tabla `kDaemonVerbs` de `handleRpcRequest`, en `serve.cpp`), sin
pasar por la caché de lecturas:

| Verbo | Argumentos | Respuesta |
| --- | --- | --- |
| `--zfs-send-to-peer-async` | ver arriba | `JOB_ID=`, `STATE=running` |
| `--file-send-to-peer-async` | `<fichero> <host> <puerto> <testigo>` | `JOB_ID=`, `STATE=running` |
| `--job-submit` | `<verbo> [args…]` | `JOB_ID=`, `STATE=running` |
| `--job-status` | `<id>` | `JOB_ID`, `STATE`, `BYTES`, `RATE_MIB_S`, `ELAPSED_SECS`, `STARTED_AT`, `FINISHED_AT`, `ERROR_CODE`, `ERROR_ARGS`, `DESCRIPTION`, `PROGRESS_LINE` si hay; en un `mutation`, además `CMD`, `RC` y `OUT` (en una línea) |
| `--job-list` | — | una línea `JOB={…}` por trabajo (id, state, type, snap, bytes, rate, elapsed, started, finished, error_code, error_args, desc), del más nuevo al más viejo, como mucho 20, y `JOBS_COUNT=` |
| `--job-cancel` | `<id>` | `JOB_ID=`, `CANCELLED=1` |

- `--job-submit` solo acepta los verbos de `requests::canEnqueue` (`src/commands/requests.cpp`,
  una sola lista para cliente y daemon): `--mutate-advanced-breakdown`,
  `--mutate-advanced-assemble`, `--mutate-advanced-todir`, `--tree-send-to-peer` y
  `--mutate-copy-local`.
- `--job-cancel` cancela un trabajo `running`, o uno `gsa-level` que espera turno en cola. En
  Unix además manda `SIGTERM` al `zfs send`; en todos los sistemas basta el estado para que el
  relé se detenga. Un id desconocido da `ERROR=job not found`; uno que no está en marcha,
  `ERROR=job not running`.
- `--health` sigue anunciando `JOBS_SUPPORT=1`; el cliente solo lanza un trabajo cuando los dos
  daemons lo dicen (`transfer.cpp`, `supportsJobs`).

## Otros verbos de este canal

### `--zfs-send-stream <snap> <base> <banderas> [<testigo>]`

`zfs send` escrito en la MISMA conexión TLS por la que se pidió: lo usa el daemon que **trae**
(programaciones con `schedule-origin`), que abre él la conexión hacia el origen, así que no
hace falta un puerto abierto en el que trae ni que el origen sepa su dirección. Lo atiende
`serve.cpp` directamente.

### `--zfs-pipe-local <carga-b64>` (no en Windows)

`zfs send … | zfs recv …` dentro de una misma máquina, tipado y síncrono. La carga es
base64(array JSON) de **exactamente dos** elementos, cada uno base64(array JSON) con un argv
sin el `zfs` inicial; el primero tiene que empezar por `send` y el segundo por `recv`. Ejemplo
decodificado: `[["send","-wLecR","tank/ds@snap"], ["recv","-Fus","tank/backup/ds"]]`.

El daemon monta la tubería él mismo (`pipe()` + `fork()` ×2 + `execvp("zfs", …)`), recoge el
stderr de las dos puntas y devuelve el rc de `recv` (o el de `send` si `recv` dio 0). **No
interviene ningún shell.** Rechaza con rc=2 una carga inválida o con otro número de elementos o
primeros tokens. Sin avance. Hoy el cliente no lo usa: un `send` dentro de la misma máquina va
también como trabajo `send-to-peer` hacia `127.0.0.1`.

Sustituyó a `--zfs-pipe-local-async`, que ejecutaba `sh -c <cmd>` como root y se retiró.

### `--mutate-copy-local <carga-b64>`

Copia y sincronización dentro de una máquina. `carga` es base64(array JSON) de cadenas:

```
[delete("0"|"1"), dryRun("0"|"1"), src1, dst1, src2, dst2, ...]
```

Copia con el motor propio (`copytree`), sin `rsync` (`--mutate-rsync-local` se retiró el
2026-10-12). Conserva dueño, modo, fechas al nanosegundo, enlaces simbólicos y duros, ficheros
especiales, huecos, xattr y ACL (POSIX en Linux, NFSv4 en FreeBSD, extendidas en macOS). Un
origen que es un fichero se copia a la ruta final dada; un directorio, su contenido dentro del
destino.

En seco (`dryRun=1`) devuelve una línea por cambio —`+` nuevo, `!` cambia de tipo, `>`
contenido, `.` solo metadatos, `-` se borra— y el resumen
`FILES= DIRS= SYMLINKS= SPECIALS= HARDLINKS= BYTES= UNCHANGED= DELETED=`. Un fallo en una
entrada no corta la copia: se sigue y al final rc=1 con todos los motivos. Rechaza con rc=2
una carga inválida, menos de 4 campos, una lista de rutas impar o rutas no absolutas.

Entre máquinas, la copia de ficheros es `--tree-recv-listen` en el destino y
`--tree-send-to-peer` (encolado con `--job-submit`) en el origen.

### `--repair-alt-mountpoints [apply]` (no en Windows)

Repara datasets que quedaron con el punto de montaje cambiado por una operación cortada sin
remedio (SIGKILL, corte de luz, sustitución del daemon a mitad). El dataset conserva la
propiedad `org.zfsmgr:savedmountpoint`, que es la miga de pan para deshacerlo.

Busca los datasets con esa propiedad puesta en local (`zfs get -s local`) y, de cada uno,
informa del punto de montaje guardado y del actual.

- **Sin argumentos: solo informa.** Se puede llamar para diagnosticar.
- **Con `apply`:** desmonta, devuelve `mountpoint` al valor guardado y quita la propiedad, en
  ese orden. Si la restauración falla, **la propiedad no se quita**, para que la siguiente
  pasada lo vuelva a encontrar. rc=1 si algo falló.

Salida: una línea `STRANDED=` por dataset encontrado, `REPAIRED=` por cada uno restaurado, y
los contadores `STRANDED_COUNT` / `REPAIRED_COUNT` / `FAILED_COUNT`. Se sirve por RPC: no admite
entrada libre (solo `apply`) y solo toca datasets con nuestra propiedad.
