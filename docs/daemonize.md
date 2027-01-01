# Cómo habla el cliente con el daemon

## La regla

Ningún cliente (el CLI, y la interfaz, que ejecuta órdenes del CLI) opera sobre una máquina
sin su daemon (`zfsmgr-agent`, que corre como root). Cada operación es una **petición tipada**:
un verbo del agente (`--dump-*` para leer, `--mutate-*` para cambiar, y unos pocos más) con sus
argumentos. SSH es el **transporte**, no un intérprete: lleva el túnel hasta el daemon, y se usa
para instalarlo (`install-daemon`), traer su material TLS y copiar la clave (`authorize-key`).

Excepciones que siguen ejecutando órdenes por SSH, a día de hoy:

- `holds` lee con `zfs holds -H` (con sudo) por SSH (`src/cli/shell_inspect.cpp`).
- `fromdir`, cuando la copia del árbol entre daemons no es posible, sigue por una tubería
  `tar` por SSH que solo pide daemon en el destino (`src/cli/shell_advanced.cpp`).
- Comprobaciones del arranque y de la conexión: si sudo eleva (`id -u`), con qué dirección ve
  el origen a este equipo (`echo $SSH_CLIENT`), `probe`.

## Los dos caminos

Los dos validan el certificado del daemon por **fijación** (no por CA) y se autentican con
certificado de cliente (mTLS). El punto de entrada es `ejecutarAgente` (`src/cli/session.cpp`).

- **Esta máquina** (conexión LOCAL): `runLocalAgentRpc` (`src/base/transportrpc.h`) conecta
  por TLS al puerto del daemon (47653 por omisión) en la dirección que dice su `agent.conf`
  (`127.0.0.1` si escucha en un comodín). El material TLS se lee de `/etc/zfsmgr/tls/`, que es
  de root —puede pedir elevar— y se guarda en memoria cinco minutos
  (`ensureLocalDaemonTlsMaterial`).
- **Otra máquina** (conexión SSH): `tryAgentRpcOverSsh` abre, o reutiliza, un túnel `ssh -L`
  hacia `127.0.0.1:<puerto>` del remoto y habla con el daemon una línea JSON por petición. El
  material TLS de cada conexión está en `trust-store.json` (ver abajo). Si algo falla, el
  motivo queda anotado (`retryReasonByConnKey`) y se espera un poco antes de reintentar; el
  mensaje al usuario lo incluye (falta TLS, máquina apagada, daemon no instalado…).
  **Una mutación que llegó al daemon y no tuvo respuesta devuelve rc=124 y no se repite**:
  repetirla sería ejecutar dos veces algo destructivo.

No hay camino de vuelta a `zfs`/`zpool` en crudo: si el daemon no contesta, la orden falla con
el motivo.

## El material TLS

Al instalar el daemon (`install-daemon`, o `install-daemon-local` desde los instaladores) se
generan en la máquina `server.crt`/`server.key`, el certificado de cliente `client.crt`/
`client.key` y el de traer `puller.crt`/`puller.key` (ver
[diseno_y_funcionamiento_gsa.md](./diseno_y_funcionamiento_gsa.md), «Credencial limitada»), en
`/etc/zfsmgr/tls/` (`C:\ProgramData\ZFSMgr\agent\tls\` en Windows). El cliente trae el del
servidor, el de cliente y su clave, y los guarda en `trust-store.json`, con la clave privada
cifrada bajo la clave de datos (la que abren la contraseña maestra o una llave FIDO2). En una
red (`network seed`/`join`, ver [diseno_red_unica.md](./diseno_red_unica.md)) ese material va
también en el documento de la red.

## En el daemon: una tabla de verbos

- **`src/daemon/verbs.cpp`** es LA tabla de verbos (`TablaDeVerbos`, con `t.pon({"--verbo"},
  manejador)`): la misma para las dos puertas del agente, la RPC y la línea de órdenes
  (`zfsmgr-agent --dump-…`). Cada manejador recibe una `Peticion` (`cmd`, `params`, `argv0`),
  comprueba sus argumentos —uso incorrecto: rc=2 con el código `usage`— y ejecuta `zfs`/
  `zpool` con un argv, nunca con un shell (`runExecCapture`). Los fallos van como códigos
  (`ponCodigo`, catálogo `base/agentmsg`) para que el cliente los diga en su idioma.
- Unos pocos verbos los contesta el propio servidor porque necesitan su estado: la tabla
  `kDaemonVerbs` de `handleRpcRequest` (`src/daemon/serve.cpp`): `--health`, `--heartbeat`,
  `--dump-daemon-log`, `--wait-for-event`, los de trabajos y envíos asíncronos
  ([daemon2daemon.md](./daemon2daemon.md)), los de presencia (abajo) y los de la red
  (`--net-get`, `--net-put`, `--net-offer`).
- Las lecturas pasan por una caché corta (`runThroughCache`), y una mutación correcta invalida
  lo que toca.
- `--health` publica `CAPS=` (qué sabe hacer) además de la versión: para decidir si una función
  está disponible se pregunta por la capacidad, no por la versión.

Cómo añadir un verbo y la orden que lo usa: [adding_a_command.md](./adding_a_command.md).

## Presencia: quién tiene ZFSMgr abierto

Cada sesión interactiva —la interfaz, o el intérprete del CLI en un terminal— se anuncia a los
daemons de todas las máquinas a las que llega, para que otra sesión sepa que no está sola. Los
contesta el propio daemon (no pasan por la caché ni por la tabla de verbos):

| Verbo | Argumentos | Qué hace |
|---|---|---|
| `--session-announce` | `<id> <gui\|cli> <máquina> <usuario> <pid> <desde>` | Está aquí, o sigue aquí. `desde` en segundos desde la época. Responde `OK` y `EXPIRES=90`. |
| `--session-leave` | `<id>` | Se fue. Un id desconocido no es error: puede haber caducado ya. |
| `--session-list` | — | Una línea `SESSION={"id","kind","host","user","pid","since","seen_ago"}` por sesión y `SESSIONS_COUNT=<n>`. |
| `--session-ask-close` | `<id> <máquina> <usuario>` | Pide a esa sesión que se cierre; los dos últimos son quién lo pide. Se le dice en la respuesta a cada anuncio siguiente (`CLOSE_ASKED=1`, `CLOSE_BY_HOST`, `CLOSE_BY_USER`), así que se entera en menos de 30 s. |
| `--session-kill` | `<id>` | Termina el proceso de una sesión colgada: SIGTERM y, a los 5 s, SIGKILL (en Windows, TerminateProcess). Solo el daemon de la máquina donde corre (`session_not_here` en los demás) y solo si ese PID sigue siendo la interfaz o el CLI (`session_not_zfsmgr`): un PID reutilizado no se toca. |

- **Solo en memoria**, y se olvida a los 90 s del último anuncio: una sesión que murió, o cuya
  máquina se apagó, no deja nada atrás, y reiniciar el daemon empieza limpio.
- El cliente anuncia cada 30 s (src/cli/presence.cpp): un hilo y una sesión de fondo por
  máquina, como el monitor de estado, para que una apagada no retrase a las demás. Se rehace
  si cambian las conexiones, con el mismo id para todo el proceso.
- Solo la credencial completa; la de traer no los tiene en su lista cerrada.
- Los campos se validan (imprimibles, cortos, `pid` y `desde` numéricos) y caben 64 sesiones:
  lo que llega se enseña a otras personas tal cual.
- Una máquina solo tiene una sesión interactiva a la vez (src/base/sessionlock.h); varias a la
  vez en la lista son, por tanto, de máquinas distintas.
- Quien recibe la petición de cierre: el intérprete del CLI termina como al final de la
  entrada —en el acto si espera una línea, tras la orden en curso si no; en Windows, en el
  siguiente indicador o tecla—, cerrando túneles y montajes como siempre. La interfaz lo dice
  con una cuenta atrás de 20 s y deja elegir «Seguir abierto». `sessions close <máquina>
  [--force]` en el CLI, y los botones del aviso en Estado, son la otra punta.
- Antes de cambiar una máquina —destruir, rollback, send o recibir un fichero, borrar ficheros,
  `cp --delete`, crear o exportar un pool, labelclear, breakdown/assemble, todir/fromdir— la
  pregunta de confirmación lleva una nota por cada sesión de OTRA máquina que llegue a esa
  (`Pregunta::maquinas`, src/cli/shell_confirm.cpp). Se pregunta solo a los daemons afectados,
  con 5 s de plazo, y solo cuando hay a quién preguntar (terminal o interfaz); con -y no.
