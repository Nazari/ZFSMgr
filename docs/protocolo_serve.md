# Protocolo de `zfsmgr-cli --serve`

`--serve` convierte el intérprete en un servicio para otro programa: la interfaz gráfica, o
cualquier guion que prefiera hablar JSON a leer tablas. Es el ÚNICO camino por el que la
interfaz gráfica actúa o lee: no lanza `ssh`, no lee `config.json`, no decide reglas de ZFS.
Lo que no se puede pedir por aquí, la interfaz no lo hace; se añade antes al CLI.

Este documento es el contrato. Cada punto está fijado por un caso de la batería
(`scripts/prueba_cli.py`, grupos `casos_servicio` y `casos_servicio_conexiones`). Cambiarlo
es cambiar las dos puntas a la vez: no hay compatibilidad con versiones anteriores.

## Arranque

```
zfsmgr-cli --serve [--lang es|en] [--config-dir <dir>] [--password-fd <n>] [--data-key]
            [--presence gui[:<pid>]] [--session | --take-session]
```

- **Contraseña maestra.** Con `--password-fd`, se lee de ese descriptor. Sin él, es la
  PRIMERA línea de la entrada estándar (vacía si no hay nada cifrado). Nunca por argumento
  ni por entorno.
- **`--data-key`.** La primera línea no es la contraseña sino la CLAVE DE DATOS que otro
  servicio ya abrió (la trae su `ready`, abajo). La interfaz abre una sola vez —con la
  contraseña o tocando la llave— y arranca con ella el servicio de cada máquina: si no, cada
  uno pediría su propio toque. Si no abre: `{"type":"error","text":"wrong data key"}`.
- Si no abre los secretos, sale con código 1 tras escribir
  `{"type":"error","text":"wrong master password"}`.
- Si abre, escribe una vez `{"type":"ready","version":"1.4.3.959941325"}`: `version` es la
  de este zfsmgr-cli, con su compilación. Puede traer:
  - `"warning"`: un aviso al cargar la configuración, para enseñarlo tal cual;
  - `"no_master": true`: todavía no hay contraseña maestra (primera vez); la interfaz ofrece
    crearla;
  - `"data_key"`: la clave de datos, para `--data-key` (no viene si se arrancó con ella);
  - `"network"`: siempre, `true` si este ordenador ya está en una red (una sola configuración
    para todas sus máquinas, ver docs/diseno_red_unica.md). El instalador ofrece crear una o
    unirse a una cuando es `false`.
- `--lang` decide el idioma de TODOS los textos: errores, preguntas, avisos.
- **`--presence gui[:<pid>]`.** Este servicio anuncia la sesión de la interfaz a los daemons
  de todas las máquinas conectadas, cada 30 s y desde que está `ready`, y se despide al
  terminar. Se le pasa SOLO al primer servicio, el que vive tanto como la ventana; los de cada
  máquina no anuncian nada. Ver «Presencia» en docs/daemonize.md.
  `--presence gui`, sin PID, anuncia el del propio servicio: es lo que usa la interfaz Java,
  que vive sobre su servicio. Con `:<pid>` anuncia ese PID en su lugar. Así un cierre a la fuerza desde otra máquina termina un
  `zfsmgr-cli`, que es lo único que un daemon acepta terminar, y la interfaz se cierra al perderlo.
- **`--session`.** El servicio toma el candado de sesión de esta máquina (una sola sesión
  interactiva por máquina, ver «Una sesión por máquina» en docs/daemonize.md) como la de la
  interfaz, ANTES de leer la primera línea. Si ya la tiene otra sesión, escribe
  `{"type":"error","code":"session_busy","text":"…","holder":{"kind","user","pid","since"}}` y
  termina con código 1; `text` va ya redactado. La interfaz pregunta y vuelve a arrancar el
  servicio con **`--take-session`**, que cierra esa sesión primero (como ofrece el intérprete):
  si no puede, `{"type":"error","code":"session_not_closed","text":"…"}`.

### Cerrado: con llaves FIDO2 registradas

Si hay llaves registradas (`master-key`) y la primera línea va VACÍA, el servicio no falla:
se queda cerrado, esperando un toque de una llave registrada o la contraseña, lo que llegue
antes.

| Evento | |
|---|---|
| `{"type":"locked","key_present":true}` | Una vez, al empezar. `key_present`: hay una llave conectada ahora. |
| `{"type":"touch"}` | Esperando el toque (la llave parpadea). Se repite cuando nadie la tocó a tiempo. |
| `{"type":"key_present"}` / `{"type":"key_absent"}` | Se conectó / se quitó la llave mientras espera. |
| `{"type":"unlock_failed","reason":"password"}` | Esa contraseña no es. Sigue esperando. |
| `{"type":"unlock_failed","reason":"key","code":…}` | La llave falló: `not_registered`, `pin_required`, `failed`. Sigue esperando la contraseña. |

En cualquier momento, la contraseña en una línea, que cancela la espera del toque:

```json
{"unlock": "password", "password": "…"}
```

Al abrir, sea como sea, llega el `ready` de siempre, con `data_key`. Si la entrada se cierra
estando cerrado, el servicio termina.

Para la batería existe una llave simulada: `ZFSMGR_TEST_FAKE_FIDO=<semilla>[:<ms>]` en el
entorno del CLI (`none`: ninguna llave conectada). Solo abre lo que se registró con ella.

## Peticiones

Una por línea, en la entrada estándar:

```json
{"id": 7, "line": "ls zfsm://unib/ppal", "format": "json"}
```

| Campo | |
|---|---|
| `id` | Número que elige el cliente. Vuelve igual en todos los eventos de esa petición. |
| `line` | Una orden del intérprete, exactamente como se escribiría en el terminal. |
| `format` | Opcional: `json` (por omisión), `text` o `tsv`, solo para esta petición. |

- El servicio atiende **UNA orden cada vez**. El cliente no manda otra petición hasta recibir
  el `result` de la anterior. Lo único que se escribe mientras tanto son las respuestas a
  `confirm` y `secret`.
- **Para hacer cosas en paralelo, varios procesos.** Uno por conexión para las lecturas es lo
  razonable: una máquina lenta no detiene a las demás.
- Una línea que no es JSON, o sin `line`, devuelve un `result` con `rc` 2 y la causa en
  `stderr`. El servicio sigue.
- Con la entrada cerrada (EOF), o tras la orden `exit`, el servicio termina con código 0.
- **`network seed` y `network join`** se pueden pedir como `line` (las dos órdenes de
  `zfsmgr-cli network …`, para un cliente que ya tiene los secretos abiertos, como el
  instalador). Actúan sobre la configuración PROPIA de este ordenador —si ya está en una red,
  `rc` 1—; `join` pide con un `secret` la contraseña maestra de la red. Tras su `result` el
  servicio TERMINA, porque sus ficheros ya no son los de la red: el cliente arranca otro.

## Eventos

Uno por línea, en la salida estándar.

### `result`: la orden terminó

```json
{"type":"result","id":7,"rc":0,"stdout":"…","stderr":"…"}
```

- `rc` es el código de salida de la orden: 0 bien, distinto de 0 si falló. 2 es una petición
  o un uso incorrecto, y 127 una orden que no existe.
- `stdout` es la salida de la orden en el formato pedido. En `json` es UN documento. Su forma
  la documenta cada orden: ver «Salidas JSON» abajo.
- `stderr` son los avisos y errores, ya redactados para enseñarlos a una persona.
- La salida llega **entera al final**: no hay avance mientras la orden corre. Lo que tarda
  (envíos, breakdown, assemble…) se lanza como TRABAJO del daemon: la orden devuelve en el
  acto el id del trabajo, y el avance se lee con `jobs` o `job <id>`.

### `confirm`: la orden pregunta antes de seguir

```json
{"type":"confirm","id":7,
 "title":"Destruir ppal/user/srvs en unib", "irreversible":true,
 "lose":["200G de datos, con sus 2 datasets hijos (Correo, DocHistorica)",
         "sus 31 snapshots, uno hecho a mano: @antes-de-migrar",
         "está montado en /home/linarese/srvs: lo que use esos ficheros dejará de encontrarlos"],
 "keep":["la copia que trae fc16 (back/user/srvs)"],
 "notes":[],
 "type_to_confirm":"srvs",
 "text":"Destruir ppal/user/srvs en unib\nEsto no se puede deshacer.\n…"}
```

- Lo redacta el CLI, ya en el idioma de `--lang`, y calcula lo que puede preguntándolo a la
  máquina: tamaño, hijos, snapshots hechos a mano, dónde está montado, qué copias hay en otras
  máquinas. Lo que no puede preguntar no sale; nunca se supone.
- `text` es la pregunta entera en texto, la misma que enseña el terminal: para un cliente que
  no quiera pintar los campos.
- `irreversible` es lo que no se puede deshacer. `lose`, `keep` y `notes` pueden venir vacíos.
- Se contesta con `{"id":7,"answer":true}` o `false`.
- Con `type_to_confirm` no vacío, la respuesta tiene que traer la palabra escrita por la
  persona: `{"id":7,"answer":true,"typed":"srvs"}`. **La comprueba el CLI**: un `true` sin ella,
  o con otra, se toma por un no (`rc` 1, y en `stderr` el porqué).
- El cliente lo enseña tal cual: no lo reescribe ni decide por su cuenta si hace falta preguntar.

### `secret`: la orden necesita un secreto

```json
{"type":"secret","id":7,"text":"Contraseña de sudo para «unib»:"}
```

- Se contesta con `{"id":7,"secret":"…"}`, o `{"id":7,"secret":null}` para no darlo.
- Una misma orden puede pedir varios: la frase de cifrado se pide dos veces.

### `close_asked`: piden que esta sesión se cierre

```json
{"type":"close_asked","host":"unib","user":"ana"}
```

Solo en el servicio arrancado con `--presence`. Alguien, desde otra máquina, ha pedido con
`sessions close <esta máquina>` que la sesión se cierre: `host` y `user` dicen quién. Llega como
mucho una vez, en cualquier momento —también entre una petición y su `result`—. Qué hacer lo
decide la interfaz: decírselo a la persona y cerrarse, salvo que elija seguir.

## Configuración compartida

El servicio lee `config.json` al arrancar (en un ordenador que está en una red, el de la
configuración de la red, bajo `~/.config/ZFSMgr/network/`), y **vuelve a leerlo** antes y después de cada
orden si su fecha o su tamaño han cambiado. Así ve las conexiones que otro proceso crea,
borra, conecta o desconecta: el terminal, u otro `--serve` de la misma interfaz. El cliente
no tiene que reiniciarlo ni avisarle.

## Salidas JSON

El cliente solo depende de las salidas listadas aquí; cada una tiene su caso en la batería.
Un campo nuevo se puede añadir sin avisar. Quitar o renombrar uno es un cambio de contrato.

| Orden | Documento |
|---|---|
| `ls zfsm://` | `{"connections":[{"id","name","connected","type","os","uid",…}]}`: las máquinas; `uid` es su identidad, la que lista `peers` |
| `ls zfsm://<conexión>` | `{"pools":[{"name","imported","size","free","health",…}]}` |
| `ls -r zfsm://<conexión>/<pool>` | `{"entries":[{"name","type","used","encryption","mounted",…}]}`, todo el árbol |
| `jobs [--history] zfsm://<conexión>` | `{"jobs":[{"id","state","type","description","bytes","started","finished","error",…}]}`; horas en ISO UTC |
| `status zfsm://<conexión>/<pool>` | `{"pool","state","status","action","scan","errors","devices":[{"name","state","read","write","cksum","note","depth","leaf"}]}`: el texto de `zpool status`, leído; `depth` 0 es el pool o una sección (`logs`…) |
| `ls <dataset>+properties` | `{"properties":[{"property","value","source"}]}` |
| `ls <dataset>+content[/<ruta>]` | `{"entries":[{"name","type","size","modified",…}]}`; `type`: `file`, `directory`… |
| `breakdown --list --on <dataset>` | `{"directories":[{"dir","bytes","files"}]}` |
| `install-daemon -a --check` | `{"items":[{"connection","daemon","action","cli","cli_action","code","cli_code"}]}`; `code`: `install`, `update`, `ok`, `latest` (ya tiene el que hay para instalar), `ahead`, `disconnected`; `cli_code`: `update`, `ok`, `skip`. `action` y `cli_action` son texto para una persona |
| `peers zfsm://<conexión>` | `{"peers":[{"id","host","port","uid","role"}]}`; `role` es `pull`, `full` o `-` (daemon anterior a saberlo) |
| `peers --check --on zfsm://<conexión>` | `{"checks":[{"id","connection","uid","host","role","state","detail"}]}`: desde el daemon de esa máquina, con sus llaves, a cada otra que conoce. `state`: `ok`, `no_credentials`, `unreachable` (casi siempre: la otra no escucha en la red), `refused` o `unknown`; `connection` es la conexión de ESTE cliente a la que corresponde esa llave (`-` si ninguna); `detail`, la versión del otro daemon o el motivo |
| `ls <conexión/pool/dataset>` | `{"entries":[…]}`, una fila por hijo |
| `overview [-a]` | `{"machines":[…],"warnings":[…]}`; ver abajo |
| `probe <conexión>` | un objeto con lo que hay al otro lado; ver abajo |

*(Esta tabla crece con cada orden que use la interfaz nueva.)*

### `overview`

```json
{
  "machines": [
    {
      "connection": "fc16", "os": "Linux", "reachable": true,
      "daemon_version": "1.4.2.489679014", "daemon": "ok",
      "status": "warning",
      "pools": [{"name": "back", "health": "ONLINE", "size": "2.46T", "free": "749G",
                 "capacity": 70, "status": "ok"}],
      "schedules_checked": true,
      "schedules": [{"dataset": "back/user/srvs", "kind": "pull", "peer": "zfsm://unib/ppal/user/srvs",
                     "state": "ok", "last_snapshot": "GSA-daily-…", "last_snapshot_time": 1795000000,
                     "last_level_time": 1795000000, "job": "", "error": ""}],
      "jobs": [{"id": "…", "state": "running", "type": "gsa-pull", "snap": "…", "description": "…",
                "bytes": 2100000000, "rate": 94.1, "elapsed": 23}]
    }
  ],
  "warnings": [{"level": "warning", "connection": "fc16", "subject": "pool sback",
                "text": "el pool sback de fc16 funciona con algún disco que falta o falla: …"},
               {"level": "warning", "connection": "fc16", "subject": "session",
                "session": "3f9c0a7e51d2b864",
                "text": "ZFSMgr también está abierto en otra máquina: …"}],
  "sessions": [{"id": "3f9c0a7e51d2b864", "kind": "cli", "host": "unib", "user": "linarese",
                "pid": 4242, "since": 1795450000, "seen_ago": 12, "machines": ["fc16"]}]
}
```

- Códigos fijos, iguales en cualquier idioma: `status` de máquina y de pool (`ok`, `warning`,
  `error`), `daemon` (`ok`, `latest` —más viejo que el cliente pero el último que hay para instalar, sin aviso—, `outdated`, `ahead`, `unknown`), `kind` (`push`, `pull`, `local`) y
  `state` de programación (`ok`, `error`, `pending`, `paused`). Cada programación lleva `keep`,
  lo que guarda: `{"hourly","daily","weekly","monthly","yearly"}`. Las apagadas con `--off`
  salen como `paused`.
- Una máquina que no responde lleva `reachable: false` y `reason`, sin el resto de campos.
- `warnings` van ya redactados en el idioma de `--lang`, los errores primero. Qué es un aviso lo
  decide el CLI: el cliente solo los enseña.
- Para un panel, mejor `overview <conexión>` en el `--serve` de cada máquina, en paralelo, que
  un solo `overview -a`: así una máquina apagada no retrasa a las demás.
- `sessions`: las sesiones interactivas de OTRAS máquinas —interfaces e intérpretes del CLI en
  un terminal— que conocen los daemons preguntados (ver «Presencia» en docs/daemonize.md); la
  de esta máquina no sale, porque en cada máquina solo hay una y es esta. Cada una lleva su
  aviso, de `subject` `session` y con su id en `session`: preguntando máquina a máquina, la
  misma sesión vuelve de cada máquina a la que llega, y el cliente la enseña UNA vez.

### `probe`

Lo que pregunta el asistente de conexión nueva: si la máquina responde y qué hay en ella. Va por
SSH y no al daemon, porque en una máquina nueva todavía no lo hay. Funciona también con una
conexión desconectada. `create` sin `--os` usa la misma detección del sistema.

```json
{
  "connection": "unib", "configured_os": "Linux", "reachable": true,
  "os": "Linux", "os_detail": "Arch Linux", "os_matches": true,
  "sudo": "ok", "sudo_detail": "",
  "openzfs": "ok", "openzfs_version": "2.4.4",
  "daemon": "ok", "daemon_version": "1.4.3.959941325",
  "status": "ok",
  "warnings": [{"level": "warning", "subject": "daemon", "text": "…"}]
}
```

- Códigos fijos: `os` (`Linux`, `macOS`, `FreeBSD`, `Windows`), `sudo` (`ok`,
  `wrong_password`, `smartcard_pin` —sudo pide el PIN de una tarjeta y no se le manda la
  contraseña—, `needs_password`, `missing` —sin sudo instalado—, `could_not_check`,
  `not_used`), `openzfs` (`ok`,
  `too_old`, `not_loaded`, `missing`, `unknown`), `daemon` (`ok`, `outdated`, `latest` —más
  viejo que el cliente, pero el más nuevo que hay para instalar—, `ahead`, `unknown`,
  `unreachable`, este con `daemon_detail`) y `status` (`ok`, `warning`, `error`).
- Sin respuesta: `reachable: false` y `reason`, sin el resto.
- `rc` es 1 cuando `status` es `error`: la conexión no sirve tal como está (el sistema no es el
  que dice, sudo no acepta la contraseña, falta OpenZFS…). Los `warnings` dicen qué hacer.
