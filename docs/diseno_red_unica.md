# Una sola configuración para toda la red

Estado: **implementado** (fases 1–3) y en marcha: la red real se sembró desde fc16 el 2026-11-24
(`network seed`) y los demás ordenadores se unen con `network join`. Decisiones del usuario del
2026-11-24:

- La configuración es de la RED, no de cada máquina: la misma visión desde cualquier ordenador.
- Los secretos, cifrados, se guardan en todos los daemons.
- Una sola contraseña maestra para toda la red.

## El problema

Antes de la red, cada ordenador tenía su `~/.config/ZFSMgr/config.json` y su `trust-store.json`
(y sin sembrar una red, sigue siendo así):

- fc16 ve 6 máquinas, MMEla 3, a1278 2; unib tiene una configuración antigua sin migrar.
- Las llaves FIDO2 están registradas solo en fc16: en MMEla no sirven.
- Una dirección que cambia (FreeB, de la red de libvirt a Tailscale) se arregla a mano en cada
  ordenador y luego se reparte a los daemons (`peers --push`).
- Cada configuración tiene su propia contraseña maestra y su propia clave de datos.

## La idea

La configuración de la red es UN documento que guardan **todos los daemons** —ya se conocen entre
sí y ya guardan las programaciones—. El cliente (CLI o interfaz) lo lee de cualquiera al que
llegue, guarda una copia local y escribe los cambios en uno, que los propaga a los demás.

## Qué es de la red y qué es de cada ordenador

### Documento de red (`network.json`, igual en todas partes)

```json
{
  "schema": 1,
  "revision": 42,
  "written_by": "<uid de la máquina del cliente que escribió>",
  "written_at": 1795520000,
  "master": { "version": …, "slots": [ … ], "fido_salt": "…", "check": "…" },
  "machines": [
    {
      "uid": "c5aa63e237974d848427b62b044ae5a5",
      "name": "unib",
      "os": "Linux",
      "addresses": ["unib", "100.99.167.18"],
      "ssh": { "user": "linarese", "port": 22, "family": "auto" },
      "sudo": true,
      "secrets": { "password": "<cifrado con la clave de datos>" },
      "tls": { "port": 47653, "server_cert": "<cifrado>", "client_cert": "<cifrado>",
               "client_key": "<cifrado>" }
    }
  ],
  "mac": "<HMAC del documento con una clave derivada de la clave de datos>"
}
```

- **Identidad = `uid`** de la máquina (el que ya lee cada daemon de sí mismo), no el nombre: el
  nombre es una etiqueta que se puede cambiar.
- **`master`**: el bloque de ranuras de hoy (`storefiles.h`, «THE DATA KEY»): la clave de datos
  envuelta una vez por la contraseña maestra y una vez por cada llave FIDO2 registrada. Al ser de
  la red, **una YubiKey registrada una vez abre en todos los ordenadores**.
- **`addresses`**: varias, en orden. Cada cliente usa la primera que le responde: desde fc16,
  FreeB es `192.168.122.119`; desde MMEla, `freeb`. Se acaba «arreglar la dirección en un sitio y
  repartirla».
- **Secretos** (contraseña SSH/sudo y el material TLS: los dos certificados y la clave privada de
  cliente): cifrados con la clave de datos (`encv1$…`); `fromJson` rechaza un documento con un
  secreto en claro. Un daemon guarda un bloque que **no puede leer**: sin la maestra o una llave, root en
  cualquier máquina solo ve texto cifrado.

### Local a cada ordenador (`~/.config/ZFSMgr/network/`)

- **`network.json`**: la copia del último documento de red adoptado, firmado tal como lo sirven
  los daemons (para arrancar sin red y deprisa).
- **`local.json`**: `key_paths` (ruta de la clave SSH por `uid`: depende del sistema y del
  usuario de este ordenador) y `preferred_address` (la dirección que este ordenador prueba
  primero por `uid`; al arrancar se guarda la primera que responde).
- **`config.json` y `trust-store.json`**: la materialización del documento (ver 3b).
- Las preferencias de la interfaz no son de la red: la interfaz Java las guarda en sus
  `java.util.prefs`, y el idioma del CLI sale de `app.language` de `config.json`.
- **«Esta máquina»** ya no es una conexión aparte: es la de la red cuyo `uid` coincide con el de
  este ordenador (o ninguna, en un portátil sin ZFS: el modo cliente de la fase A).

## Integridad: los daemons guardan, pero no pueden falsificar

Que un daemon no pueda LEER los secretos no basta: root en una máquina podría MODIFICAR el
documento —cambiar la dirección de otra máquina por la suya para recoger la contraseña SSH que el
cliente le mande—. Por eso:

- El documento lleva un **HMAC** con una clave derivada de la clave de datos (HKDF, etiqueta
  propia). Solo quien abre la red —con la maestra o una llave— puede escribir un documento válido.
- El cliente **verifica el HMAC** al leerlo y **rechaza** uno que no verifica, diciendo de qué
  daemon vino.
- **Sin vuelta atrás**: el cliente rechaza una revisión MENOR que la de su copia (un daemon que
  sirva un documento viejo, válido pero superado). El HMAC cubre la revisión.

Los daemons validan solo la forma (`network::fromJson`: JSON, esquema 1, `uid` y nombre únicos,
ningún secreto en claro; como mucho 2 MB en base64; revisión ≥ 1 y un `mac`) y las revisiones:
no tienen la clave para más.

## Guardar y propagar

### En el daemon

- Fichero `/etc/zfsmgr/network.json` (Windows: `C:\ProgramData\ZFSMgr\agent\network.json`),
  solo root (0600), escritura atómica. Las 5 revisiones anteriores se guardan al lado, en
  `network.d/rev-<n>.json`: un daemon asaltado podría servir basura con una revisión mayor —los
  clientes la rechazan— y la buena tiene que seguir en algún sitio.
- Verbos (`src/daemon/netconfig.cpp`; los atiende el propio servidor, tabla `kDaemonVerbs` de
  `serve.cpp`):
  - `--net-get` → `REVISION=`, `MAC=` y, si tiene documento, `DOC=` (base64). `REVISION=0`:
    ninguno todavía.
  - `--net-put <revisión-base> <documento-base64>` → lo acepta solo si `revisión-base` es la que
    tiene (comparar-e-intercambiar) y la nueva es mayor; si no, `net_conflict` con la suya.
  - `--net-offer <documento-base64>` → el de otro daemon: se queda con él si gana
    (`network::offeredWins`: revisión mayor; a igual revisión y distinto contenido, el `mac`
    mayor, para que todos acaben con el mismo). Contesta `ADOPTED=0|1` y `REVISION=`.
- Lo que acepta o adopta lo **ofrece a los demás daemons** (`--net-offer`, en un hilo aparte) con
  las credenciales que ya tienen (las de `peers`). Un hilo, a los 20 s de arrancar y luego cada 5
  minutos, pregunta a cada par (`--net-get`) y se trae la suya si gana, o le ofrece la propia si
  la del otro va por detrás. Una máquina que estuvo apagada se pone al día sola.

### En el cliente

- Al arrancar, tras abrir la maestra: la copia local, y `--net-get` a las máquinas a las que
  llega; si alguna tiene una revisión mayor y su HMAC verifica (`network::judge`), se adopta y se
  rematerializa. Uno que no verifica se rechaza diciendo de qué daemon vino.
- Al cambiar algo (añadir máquina, cambiar dirección, contraseña de sudo, registrar una llave):
  se escribe en UN daemon con `--net-put` sobre la revisión que se tenía. Si otro escribió antes
  (`net_conflict`), se trae la nueva, se vuelve a aplicar el cambio y se reintenta: dos cambios a
  la vez no se pisan.

## Altas

- **Crear la red**: `zfsmgr-cli network seed` en un ordenador sube su configuración —con su
  contraseña maestra y sus llaves— a todos los daemons a los que llega, que no pueden tener
  ninguna todavía, y ese ordenador se une. Sin sembrar, no hay red: cada ordenador sigue con su
  configuración.
- **Añadir una máquina**: se crea la conexión (SSH) y se instala su daemon; el cambio se publica
  en cuanto el daemon da su `uid` (hasta entonces queda solo en este ordenador y se avisa). Las
  credenciales entre daemons siguen siendo cosa de `peers --push`.
- **Un ordenador nuevo** (p. ej. un portátil sin ZFS): `zfsmgr-cli network join`, que necesita
  llegar a UN daemon con la configuración que ya tiene y la contraseña maestra de la red. Hoy eso
  exige SSH a esa máquina; con la **fase B** (TLS directo con certificado de cliente propio)
  bastaría con autorizarlo desde un ordenador que ya esté dentro.

## Migración (una vez; sin compatibilidad hacia atrás) — hecha

Decisión del usuario (2026-11-24): **la configuración válida es la de fc16** para toda la red. No
hay asistente ni mezcla: el documento de red se construye a partir de `config.json` y
`trust-store.json` de fc16 —los secretos ya están cifrados con su clave de datos y pasan tal
cual—, se escribe en todos los daemons, y los demás ordenadores la adoptan con la contraseña
maestra de fc16 (o sus llaves FIDO2), dejando solo su `local.json`.

## Fases

1. **Modelo y cifrado** (capa base, sin red): el documento, su HMAC, la regla de revisiones, la
   conversión desde `config.json` + `trust-store.json`. Pruebas en `base_test`. Comprobar aquí
   que una ranura FIDO2 registrada en un ordenador abre en otro (en Windows la credencial es
   residente: verificarlo en a1278).
2. **Daemon**: `network.json`, `--net-get`/`--net-put`, propagación y puesta al día. Batería
   contra los daemons de prueba.
3. **Cliente**: CLI e interfaz leen la red; la copia local; escribir con reintento por conflicto;
   las direcciones múltiples. `--serve` lo expone a la interfaz sin cambiar lo demás del
   protocolo.
4. **Migración**: sembrar la red con la configuración de fc16 y que los demás la adopten.

## Cómo se engancha en el cliente (fase 3)

Decisión del usuario (2026-11-24): **`zfsm://local` desaparece**; cada máquina, también la
propia, se llama por su nombre de red.

- **3a (hecha, 4381137)**: `network::toClientConfig` da el documento con la forma de
  `config.json` + `trust-store.json`; la máquina cuyo `uid` es el de este ordenador
  (`osinfo::machineUuid`, el mismo código que usa el daemon) es la LOCAL, con su nombre de red.
- **3b (hecha, c76e19b)**: en modo red, el directorio que leen y escriben `storefiles`/`session` es una
  **materialización** del documento en `~/.config/ZFSMgr/network/` (`config.json`,
  `trust-store.json`, el documento firmado `network.json` y `local.json`). Leer no cambia.
  Escribir (crear/editar/quitar máquina, TLS negociado, uid, maestra, llaves) escribe ahí como
  hoy y después **publica**: se trae la última revisión de un daemon, se **fusiona** lo cambiado
  —por `uid`; las direcciones de la red se conservan y una dirección editada pasa a ser la
  primera; la dirección preferida de `local.json` no es un cambio de la red—, se sube la revisión,
  se firma y `--net-put`; con `net_conflict`, se repite. Al arrancar, tras abrir la maestra, se
  pregunta a los daemons por una revisión mayor (`judge`) y se rematerializa.
  - Una conexión recién creada sin `uid` (sin daemon todavía) no puede entrar en la red: se
    conserva en el `config.json` materializado de este ordenador (al rematerializar no se
    pierde) y se avisa hasta que su daemon dé el `uid` y se publique.
- **3c (hecha, c76e19b)**: `network seed` (fc16 sube su configuración) y `network join` (los demás descargan,
  abren con la maestra de la red y conservan solo `local.json`: rutas de claves por `uid`).
- **3d (hecha, 37fec34)**: sin `local`: la conexión de este ordenador se llama como él también
  fuera de la red; las interfaces la buscan por su tipo; la batería averigua su nombre al empezar.
- **3e (hecha, 37fec34)**: `edit --addresses a,b,…`; al arrancar, cada ordenador prueba las
  direcciones de cada máquina en orden y guarda en `local.json` la primera que le responde.

## Riesgos y preguntas abiertas

- **Todo depende de una contraseña**: quien la tenga abre la red entera (antes, solo un
  ordenador). Mitigación: llaves FIDO2 para el uso diario; la contraseña, guardada aparte.
- **Ranuras FIDO2 en Windows**: exigen credencial residente; hay que comprobar que la misma
  ranura sirve en los cuatro sistemas.
- **Tamaño**: con muchas máquinas el documento crece (certificados); se puede separar el TLS en
  otro documento si hiciera falta.
- **Un daemon con el reloj mal**: no afecta: manda la revisión, no la hora.
