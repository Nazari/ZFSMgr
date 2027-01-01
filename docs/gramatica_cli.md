# Gramática del intérprete

## Qué problema resuelve

Hoy cada orden decide por su cuenta cómo interpretar sus argumentos. Eso ha producido, ya
en producción, un fallo que se repite: **la orden acepta un argumento y no le hace caso**.

```text
zfsm://local> install-daemon oldlau
   → reinstala el daemon en LOCAL, sin decir nada
```

No es un caso aislado. Barriendo las 50 órdenes contra el código:

| Cómo resuelve el destino | Cuántas | Qué hace con un argumento suelto |
|---|---|---|
| a mano, cada una a su manera | **27** | depende de cuál |
| `destinoDePool()` / `adoptaPoolSuelto()` | 10 | lo usa si nombra un pool |
| `destinoDe()` y nada más | **5** | **lo ignora en silencio** |
| `destinoSuelto()` | 4 | lo usa, y protesta si sobra |

Las cinco mudas son `info`, `install-daemon`, `jobs`, `load-key` y `unload-key`. Las
cuatro que se portan bien son `edit`, `mount`, `promote` y `unmount`. Y las 27 restantes
—`ls`, `cd`, `create`, `copy`, `destroy`…— llevan cada una su propio troceo escrito a
mano, así que ni siquiera son un grupo: son 27 criterios.

Cuatro convenciones para la misma idea, una de ellas muda. Un quinto grupo —`status`,
`history`— tenía el mismo fallo y se corrigió a mano hace un rato, que es justamente la
señal de que corregirlo a mano no escala.

La causa no es que falte un análisis sintáctico: la línea se trocea bien. Es que **no hay
ningún sitio que declare qué argumentos admite cada orden**, así que no hay nada que pueda
comprobar que se han consumido todos. La ayuda sí lo dice —`ayuda.cpp` tiene la línea de
uso y los parámetros como DATOS— pero es documentación: nadie la contrasta con lo que el
código hace. De ahí que la ayuda haya prometido cosas que no existían (`#contenido`) y
callado otras que sí (`--on`).

**La regla que mata la clase entera de fallos es una sola: todo componente de la línea
tiene que ser consumido por una ranura declarada; lo que sobre es un error.**

## Los dos niveles

La gramática tiene dos partes, y conviene no mezclarlas porque se implementan distinto:

1. **Nivel léxico y sintáctico** — cómo se parte una línea en verbo, opciones y valores, y
   cómo se escribe una URL. Es pequeño, regular y no cambia al añadir órdenes. Esto es lo
   que un `lex`/`yacc` resuelve bien.
2. **Nivel de firma** — qué ranuras admite CADA verbo, de qué tipo es cada una y sobre qué
   nodo actúa. Esto es lo que arregla el fallo, y no cabe en la gramática sin escribir 50
   producciones a mano: va en una tabla.

## 1. Léxico

```lex
%%
[ \t]+                       /* separador, se descarta */
"+"[A-Za-z][A-Za-z0-9_-]*    return SECCION;      /* +content, +properties */
"@"[^ \t/@#]+                return INSTANTANEA;  /* @ayer */
"#"[^ \t/@#]+                return BOOKMARK;     /* #base: un bookmark de ZFS */
"--"[a-z][a-z0-9-]*          return OPCION_LARGA; /* --delete, --on */
"-"[A-Za-z]+                 return OPCION_CORTA; /* -r, -rf */
"zfsm://"                    return ESQUEMA;
[0-9]+                       return NUMERO;
[^ \t]+                      return PALABRA;
\"([^"\\]|\\.)*\"            return PALABRA;      /* entrecomillada, se desescapa */
'([^'\\]|\\.)*'              return PALABRA;
%%
```

(Boceto de diseño. El léxico construido, `src/cli/gramatica.l`, reconoce como URL lo que
empieza por `zfsm://`, lleva una barra, empieza por `@` o `#`, o es `.`, `..` o `-`; una
sección suelta como `+content` llega como palabra y la resuelve `resuelve()`. La marca de
sección fue `#` hasta 2027-01-01: ahora es `+`, y `#` nombra un bookmark, como en ZFS.)

Tres notas que no son obvias:

- **El `@` y el `#` son del léxico, no de la semántica.** Es lo que permite que
  `create @ayer` sea una instantánea y `create hijo` un dataset sin que `create` tenga que
  mirar el primer carácter a mano, que es como está hoy.
- **`-rf` es una sola opción corta con dos letras**, no dos componentes. Es como se
  comporta hoy `trocea()`.
- **Las comillas se desescapan en el léxico.** Un punto de montaje con espacios es un
  argumento, no dos. Y también cuando es el VALOR de una opción: `--flags "-w -L"` es un
  valor y no dos componentes. Faltaba esa regla, así que el valor quedaba en «"-w» y «-L"»
  se leía como un argumento suelto de la orden.

## 2. Sintaxis

```yacc
linea       : /* vacía */
            | orden
            ;

orden       : VERBO lista_componentes
            ;

lista_componentes
            : /* vacía */
            | lista_componentes componente
            ;

componente  : valor
            | OPCION_LARGA                 /* bandera:  --delete        */
            | OPCION_LARGA valor           /* con valor: --on <url>     */
            | OPCION_CORTA                 /* -r, -rf                   */
            ;

valor       : url
            | PALABRA
            | NUMERO
            | asignacion                   /* compression=lz4           */
            ;

asignacion  : PALABRA '=' PALABRA
            ;

url         : ESQUEMA cuerpo
            | cuerpo
            ;

cuerpo      : ruta sufijo_opt
            | INSTANTANEA sufijo_opt       /* @ayer: sobre el sitio actual */
            | SECCION detalle_opt          /* +content: sobre el sitio actual */
            ;

ruta        : '/' segmentos                /* absoluta: primer tramo = CONEXIÓN */
            | segmentos                    /* relativa al sitio actual */
            | '-'                          /* el sitio anterior */
            ;

segmentos   : segmento
            | segmentos '/' segmento
            ;

segmento    : PALABRA | '.' | '..'
            ;

sufijo_opt  : /* nada */
            | INSTANTANEA detalle_opt
            | SECCION detalle_opt
            ;

detalle_opt : /* nada */
            | '/' segmentos
            ;
```

**Ambigüedad que la gramática NO resuelve, y es correcto que no lo haga**: si un
`PALABRA` en posición de valor es una URL relativa o una palabra corriente. `scrub stop`
y `flush tank` tienen la misma forma. Eso no es sintaxis, es tipo de ranura: lo decide el
nivel 3.

## 3. Firmas

Cada verbo declara sus ranuras. Es la parte que no existe hoy y la que arregla el fallo.

```
firma := verbo objetivo? ranura* opcion*

objetivo := "@" tipo_nodo          # sobre qué actúa; sin él, la orden no toma destino
tipo_nodo := raiz | conexion | pool | dataset | instantanea | dataset_o_instantanea

ranura := nombre ":" tipo cardinalidad
tipo   := url<tipo_nodo>   # se resuelve y se COMPRUEBA que es de ese tipo
        | palabra_de{...}  # de un conjunto cerrado: stop, pause, start
        | vdev             # ruta de dispositivo
        | propiedad        # nombre=valor
        | ruta             # ruta del sistema de ficheros de la máquina
        | texto            # cualquier cosa
cardinalidad := "!" (exacta) | "?" (opcional) | "*" (cero o más) | "+" (una o más)

opcion := "--" nombre [ ":" tipo ] [ "=" valor_por_omision ]
```

Con eso, las órdenes del ejemplo quedan así:

```text
install-daemon  @conexion
flush           @pool
scrub           @pool  fase:palabra_de{start,stop,pause}?
trim            @pool  fase:palabra_de{start,stop,pause}?  disco:vdev?
clear           @pool  disco:vdev?
create          @dataset  nombre:texto!  props:propiedad*
create          @dataset  instantanea:url<instantanea>!  --recursive
rsync           @dataset  destino:url<dataset>!  --delete --check --wait
copy            @instantanea  destino:url<dataset>!  --base:url<instantanea>? --wait
import          @conexion  pool:texto!  --rename:texto?
```

**Cómo se llena el objetivo**, y esta es la regla única que sustituye a las tres de hoy:

1. Si hay `--on <url>` (o `--from`), esa es.
2. Si no, y la primera ranura sin llenar es una `url<tipo_nodo>` compatible con el
   objetivo, el primer componente suelto va ahí.
3. Si no, el sitio actual.
4. En los tres casos se COMPRUEBA que el nodo es del tipo declarado. Si no lo es, error.
5. **Lo que quede sin consumir es un error**, siempre. Ahí muere
   `install-daemon oldlau` silencioso.

## Cómo se conecta con los verbos del daemon

La firma no describe solo la línea: describe también **qué se le pide al agente**. Con eso,
añadir una orden deja de ser escribir una función y pasa a ser declarar una entrada.

```
verbo flush {
  objetivo  @pool
  agente    --zpool-generic  ["sync", $objetivo.pool]
  capacidad JobsSupport?     # no: es inmediata
}

verbo rsync {
  objetivo  @dataset
  ranura    destino:url<dataset>!  misma_maquina_que($objetivo)
  opcion    --delete --check --wait
  agente    --mutate-copy-local  b64(json([
              $--delete, $--check, montaje($objetivo), montaje($destino)]))
  trabajo   salvo si $--check          # las que mueven datos van como trabajo
  confirma  si $--delete: "%1 va a quedar IDÉNTICO a %2, borrando lo que sobre"
}
```

Tres cosas salen gratis en cuanto la firma es un dato:

- **La ayuda se genera de ella**, y deja de poder mentir. Los tres desajustes que hemos
  encontrado esta semana —`#contenido` que no existía, `--on` que sí y no se documentaba,
  `snapshot` retirado— eran divergencias entre dos copias de la misma información.
- **El completado con el tabulador sabe qué toca**: en una ranura `url<pool>` ofrece
  pools; en `palabra_de{...}`, esas palabras; en `vdev`, la salida de `devices`.
- **La tabla de capacidades entra aquí**: un verbo que necesita `--zfs-send-to-peer` se
  deshabilita con motivo en una conexión Windows, en vez de fallar al intentarlo.

## Decisiones abiertas

**1. Qué significa una barra inicial.** Hoy `/x` es absoluta y su primer tramo es una
CONEXIÓN, así que `flush /pruebacli` busca una conexión llamada `pruebacli`. Comprobado
estando en `zfsm://local`:

```text
history /fc16  →  «/fc16» no nombra un pool de esta máquina
history fc16   →  el historial de fc16
```
Para que esa forma signifique «el pool pruebacli de la conexión actual» hay dos caminos:

- **(a)** Dejarlo como está y escribir `flush local/pruebacli` o `flush pruebacli`.
- **(b)** Que la barra inicial signifique «desde la raíz de lo que estoy mirando»: en una
  conexión, sus pools. Es más cómodo al teclear, pero rompe que una ruta absoluta
  signifique lo mismo se escriba donde se escriba, que es lo que hace que una URL se pueda
  copiar y pegar. Y `zfsm://` completa seguiría siendo la forma no ambigua.

Recomiendo **(a)**, y que la ranura `url<pool>` acepte el nombre suelto —`flush pruebacli`—
comprobándolo contra los pools de la máquina, que es lo que ya hace hoy.

**2. Si el nombre suelto se comprueba preguntando a la máquina.** Es lo implementado y
resuelve `scrub stop` frente a `flush tank` sin vocabulario nuevo, pero mete una ida y
vuelta. Con firmas, la alternativa limpia es que el ORDEN de las ranuras decida:
`scrub [<pool>] [fase]` con `fase` de un conjunto cerrado; `stop` no está en los pools ni
en las URLs, así que cae en `fase` sin preguntar nada.

**3. Sensibilidad a mayúsculas.** Hoy los identificadores de conexión se comparan en
minúsculas y los nombres ZFS no. Conviene escribirlo, porque no está en ningún sitio.

## Estado de la migración

El mecanismo está puesto: `Objetivo` y `Ranura` en `ayuda.h`, y `prepara()` en
`shell_core.cpp` como preámbulo único. Se mide con:

```sh
python3 scripts/revisa_firmas_cli.py     # sale con error si queda alguna orden muda
```

Tandas cerradas:

1. Las **cinco mudas** —`info`, `install-daemon`, `jobs`, `load-key`, `unload-key`—, que
   eran justo las que ignoraban argumentos en silencio.
2. Las **diez de pool** —`flush`, `scrub`, `trim`, `initialize`, `clear`, `upgrade`,
   `reguid`, `export`, `status`, `history`—, que ya compartían resolución. Aquí entraron
   las primeras ranuras de verdad: `fase:palabra_de{start,stop,pause…}` y `disco:vdev`.

3. Las **trece de dataset y conexión** —`mount`, `unmount`, `promote`, `rollback`, `holds`,
   `hold`, `release`, `get`, `set`, `refresh`, `connect`, `disconnect`, `edit`—. Aquí
   aparecieron las ranuras de texto y de propiedad, y con ellas la regla de precedencia.

Aquella tanda dejó **28 de 46**. Hoy pasan **las 63** órdenes por el preámbulo único, con
**0 mudas** y ninguna que resuelva su destino a mano (`scripts/revisa_firmas_cli.py`).

### Quién se queda el primer argumento suelto

Tres reglas, en este orden. Salieron de verlo fallar en las dos direcciones:

1. Si la orden actúa sobre un **pool** y el suelto NOMBRA un pool de la máquina, es el
   destino. Se pregunta qué pools hay en vez de mirar la forma: eso deja `clear tank sda1`
   —tank el pool, sda1 el disco— y `clear sda1` —el disco, sobre el pool actual—.
2. Si no, y la **primera ranura** declarada lo acepta, es de la ranura. Sin esto,
   `get compression` tomaba «compression» por destino y preguntaba por el dataset
   `tank/datos/compression`: un nombre suelto SIEMPRE resuelve a un dataset, porque la
   existencia no se comprueba, así que el destino se lo tragaba todo.
3. Si ninguna ranura lo quiere, se prueba como destino.

Consecuencia que conviene saber: en una orden cuya primera ranura acepta texto libre
—`get`, `hold`—, el destino va por `--on`. Es el precio de que `get compression` signifique
lo natural.

La decisión de la barra inicial está tomada: **se queda como está**. `/x` es absoluta y su
primer tramo es una conexión, así que la forma completa de un pool es `/conexion/pool`.

Dos reglas que salieron al implementarlo y no estaban en el diseño:

- **Un argumento EXPLÍCITO tiene que ser exactamente lo que se pide**; el sitio ACTUAL se
  sube hasta lo que haga falta. Estando en `local/tank/datos`, `install-daemon` habla de la
  MÁQUINA —no obliga a subir a mano—, pero `install-daemon local/sobra1` se rechaza en vez
  de tomar «sobra1» por una máquina.
- **`Objetivo::Conexion` significa la conexión y nada más.** Con la comprobación laxa
  —«que la URL tenga conexión»— cualquier dataset pasaba por máquina.

## La gramática, ya construida con bison y flex

Se construyó, y la valoración de más abajo —escrita antes— se quedó corta en lo esencial.
Se conserva porque el argumento que la corrige es lo que importa:

**Lo que se descartó por «poco»: los conflictos.** Las reglas de precedencia escritas a mano
se descubrían EJECUTANDO órdenes y viendo salidas raras —`get compression` preguntando por
el dataset `tank/datos/compression`, `trim <pool> <disco>` mandando el disco donde iba el
pool—. Con bison, una ambigüedad es un error de construcción con el caso concreto delante.
La primera pasada dio **cinco conflictos**, todos la misma pregunta que la versión a mano
respondía en silencio: *si `clear /dev/sda1` lleva una URL, ¿es el pool o el disco?*

Ficheros:

- `src/cli/gramatica.l` — el léxico. **La decisión que hace posible todo lo demás**: una URL
  y una palabra son componentes distintos, y se distinguen por su FORMA. Por eso
  `scrub stop` y `scrub /local/tank` dejan de ser la misma frase, y desaparece la consulta
  al daemon para saber qué pools existen.
- `src/cli/gramatica.y` — la gramática, con `%expect 0`: si alguien introduce una
  ambigüedad, el build falla.
- `src/cli/gramatica_cli.cpp` — la frontera con C++: convierte el resultado en estructuras
  del proyecto y traduce «syntax error» a algo útil usando la firma del catálogo.

**Una producción por ORDEN, no por «forma» compartida.** La primera versión clasificaba los
verbos por forma —diez formas para 46 órdenes— y derivaba la clase de la firma declarada.
Se descartó: la gramática se lee peor y, sobre todo, **cambiar la sintaxis de una orden
obligaba a averiguar antes qué otras usaban su misma forma** y decidir si había que
partirla. Con una regla por orden, tocar `scrub` es editar la línea de `scrub`. Es más
largo y compensa.
- `src/cli/generado/` — lo generado, en el repositorio: así compilar para las cinco
  plataformas no exige bison/flex en ninguna. Se regenera con `scripts/genera_gramatica.sh`.

### Lo que la gramática cambió del lenguaje

- **El destino posicional es una URL**, salvo en las órdenes de conexión, donde una máquina
  se nombra por su identificador. Es lo que ya se había decidido con `flush /conn/pool`.
- **Las órdenes cuya ranura también acepta una URL no llevan destino posicional**: `clear`,
  `trim`, `initialize`, `rsync`, `send`, `diff`, `todir`, `fromdir`, `create`. Su destino va
  por `--on` (o `--from`). Por eso `clear tank` es el vdev «tank» del pool actual, y el pool se
  nombra con `clear --on tank`. No es una limitación arbitraria: es la ambigüedad que bison señaló.
- **`get /local/tank/x compression` ahora se puede escribir**, y antes no: con las reglas a
  mano la ranura de texto se tragaba el destino y había que usar `--on`.

### Conectado

El despacho consume `analizaLinea()`. **`trocea()` y `Opts` ya no existen**, y con ellos se
fueron `destinoDe`, `destinoSuelto`, `destinoDePool`, `adoptaPoolSuelto`, `cabeEn` y
`todasLlenas` —las cuatro maneras distintas de repartir argumentos que convivían—.

Lo que queda de `prepara()` es lo único que no es sintaxis: convertir el texto del destino
en una URL y comprobar que el nodo es del tipo que la orden pide. Treinta líneas de reglas
de precedencia se fueron con la consulta al daemon que necesitaban.

Las 63 órdenes pasan por ahí: `scripts/revisa_firmas_cli.py` lo mide.

**Los mensajes de error salen ahora del catálogo.** Antes cada orden llevaba su propio
texto de «uso:» escrito a mano, y por eso unas lo tenían y otras no. Ahora un fallo de
análisis responde con la línea de sintaxis de esa orden y, si falta una ranura obligatoria,
cuál:

```text
uso: clone <nuevo> [--from <@instantánea>]  (falta <texto>)
uso: hold <etiqueta> [-r]  (falta <etiqueta>)
```

**Lo que se rompió al migrar, y cómo se caza en adelante.** Cinco órdenes —`copy`, `rsync`,
`diff`, `todir`, `fromdir`— leían la ranura por el nombre viejo: la gramática llama
«destino» a la URL de `copy` y ellas la buscaban como «texto», así que el argumento se
perdía. `zfsmgr_gramatica_cli_test` fija ahora el contrato de nombres orden por orden, que
es donde tenía que estar.

### Las banderas del mandato original

Las órdenes que envuelven un `zfs` o un `zpool` admiten **las banderas de ese mandato**, y
solo esas. Cada orden las declara en el catálogo (`Nativa{forma, ¿lleva valor?}`), leídas de
la ayuda del propio OpenZFS; el intérprete reconstruye el argv **desde lo declarado** —no
copiando lo que llegó—, y lo que no esté en la lista se rechaza por su nombre:

```text
zfsm://local> import apar -Z
«-Z» no es una bandera de import
```

Tres cosas que se aprendieron poniéndolas:

- **Van DELANTE del nombre.** Detrás, `zpool` las toma por dispositivos o las ignora sin
  decir nada: `zpool trim pruebacli -r 100M` se tragó el ritmo en silencio.
- **Las de `zfs send` no las guarda el catálogo del intérprete sino la capa base**
  (`zfsprops::sendFlagCatalog`), porque quien tiene que hacer cumplir la lista es el
  **daemon**: es él quien ejecuta el `zfs send` con privilegios. `--flags` era texto libre
  que se troceaba por espacios y se metía tal cual en ese argv, así que
  `--flags "tank/otro@ayer"` sacaba por el socket un dataset que nadie había pedido.
  Validar solo en el cliente no valida nada.
- **`-i`, `-I` y `-t` quedan fuera a propósito**: las pone el programa a partir de `--base`
  y del testigo de reanudación.

### Una orden puede valer en varios niveles

`create` y `destroy` hacen cosas distintas según dónde se esté —conexión, pool, dataset,
instantánea— y lo deciden ellas. Declarar un `Objetivo` concreto para esas dos las rompía:
el preámbulo exigía estar en un dataset y **crear un pool desde el intérprete era
imposible**, con un «hace falta un dataset» que ni siquiera nombraba la orden. Para ellas el
objetivo es `Cualquiera`: el preámbulo no coacciona el destino y la orden reparte.

El fallo tapaba otro: la rama de crear un pool llevaba un rango construido con
`pet.lista(...).begin()` y `pet.lista(...).end()` **de dos temporales distintos**, y en
cuanto se volvió alcanzable el intérprete se caía al construir los nombres.

### Lo que se comprueba solo

`scripts/revisa_firmas_cli.py` compara las 63 órdenes entre sí, que es donde se ven los
fallos que no se ven mirando una:

- `--mudas`: órdenes que resuelven su destino a mano y pueden ignorar argumentos.
- `--sordas`: opciones que el código lee **con valor** —`pet.valor("x")`— y que el catálogo
  declara **sin** él. El léxico decide si una opción se lleva por delante el componente
  siguiente mirando su forma: sin un `<...>` ahí, la opción es una bandera suelta y el valor
  que el usuario escribió se cuela como un argumento más. Así estaba `--mountpoint`, de modo
  que `create pool disco --mountpoint /mnt/x` mandaba `/mnt/x` a la lista de DISPOSITIVOS
  del pool; y así estaban `--name`, `--type`, `--os`, `--host`, `--port`, `--user` y `--key`
  al dar de alta una conexión.

  Sigue las llamadas, y no solo el cuerpo de la orden: `create` lee `--mountpoint` dentro de
  `cmdCrearPool`. La primera versión no lo hacía y daba por bueno justo el caso que la
  motivó —se vio reintroduciendo el fallo a propósito y comprobando que no lo cantaba—.

## Valoración: ¿yacc/lex de verdad? (escrita ANTES de construirlo)

Con franqueza: **la gramática vale la pena escribirla; generar el analizador con yacc/lex
probablemente no.**

Lo que arregla los fallos que hemos visto es el nivel 3 —las firmas y la regla de que no
puede sobrar nada—, y ese nivel no es una gramática libre de contexto: es una tabla con
comprobaciones semánticas (¿este nodo es un pool?, ¿está en la misma máquina?). Yacc no lo
comprueba; llamaría a código nuestro que lo haga.

El nivel 1-2 sí es agramaticable, pero es tan pequeño que el `trocea()` actual ya lo cubre
casi entero: le faltan las comillas y la asignación `p=v` como componente. Meter dos
herramientas de construcción, dos ficheros generados y una dependencia nueva para eso
saldría caro comparado con lo que resuelve.

Lo que sí propongo tomar de la idea, que es lo valioso:

- **Escribir la gramática** —este documento— como contrato, y que la ayuda se genere de él.
- **Convertir `ayuda.cpp` de documentación en la fuente de verdad**: ya tiene la línea de
  uso y los parámetros como datos; solo le falta el tipo de cada ranura y el nodo objetivo.
- **Un único preámbulo** que resuelva objetivo y ranuras contra la firma, y falle si sobra
  algo. Las 50 funciones dejan de trocear a mano y reciben la petición ya validada.

Eso da el mismo resultado —se acaban los argumentos ignorados, las órdenes se amplían
declarando, y la ayuda no puede mentir— sin generador de analizadores. Si más adelante la
sintaxis crece (expresiones, tuberías entre órdenes, condicionales), entonces sí: la
gramática ya estaría escrita y pasar a yacc sería mecánico.

## `ls` sobre un pool enseña también su dataset raíz (2026-08-22)

> **Retirado.** Confundía: al entrar en un pool aparecía él mismo junto a sus hijos. Hoy
> `ls` de una conexión da cada pool en una fila con las dos mitades —columnas de pool y de su
> dataset raíz (tipo, usado, compresión, montado, punto de montaje)— y `ls` de un pool solo
> lista sus hijos, snapshots y bookmarks (`shell_listing.cpp`). Lo que sigue es la historia.

Un pool **es también un dataset**: el raíz. Y era el único que el intérprete no enseñaba en
ninguna parte.

La razón es estructural, no un olvido: todo dataset aparece con sus campos —usado,
compresión, montaje, punto de montaje— en el listado de SU PADRE. El raíz de un pool no
tiene padre dataset; su nivel de arriba es la conexión, y allí las filas llevan campos de
POOL (estado, tamaño, capacidad, salud), que hablan del almacenamiento y no del sistema de
ficheros. `listaDataset` se saltaba el propio objeto con un «el propio dataset no es hijo
suyo» que es correcto en general y dejaba este caso sin cubrir.

Consecuencia visible: un fichero en `/tanque/algo.txt` vive en el dataset `tanque`, y desde
el intérprete no había forma de ver cuánto ocupa ese dataset ni dónde está montado.

Ahora `ls` sobre un pool lo añade como PRIMERA fila:

```
zfsm://local/wls> ls
NAME     TYPE      USED  COMPR  STATUS   MOUNTPOINT
wls      dataset   234K  1.00   mounted  /wls
@prueba  snapshot  0B    1.04   -        -
ds1      dataset   48K   1.00   mounted  /wls/ds1
```

**Solo cuando lo listado es un pool**, no cualquier dataset: en `ls tanque/media` sus propios
campos ya se vieron al listar `tanque`, y repetirlos en cada nivel sería ruido. Aquí no se
repite nada, se rellena un hueco.

El nombre va tal cual —«wls», no «.»— porque es el nombre real del dataset y así se puede
copiar a otra orden.

Era además el modelo que seguía el servidor web, ya retirado: allí el nodo del pool iba
**fundido** con su dataset raíz.

## Patrones en las URL (2026-10-10)

`*`, `?`, `[abc]`/`[a-z]`/`[!x]` y `{a,b*}` en cualquier tramo de una URL: conexión, pool,
dataset, `@instantánea`, `#bookmark` y el detalle de `+properties`, `+content` y `+path`. Ninguno cruza `/`, y
las llaves no pueden contenerla (`zfsm://{unib,freebsd}/*`, no `{unib/ppal,…}`).

**Léxico.** Un grupo `{…}` es UNA pieza aunque lleve espacios —`{a*, b*}`, como se escribe
a mano—. Un `{` suelto sigue siendo un carácter; flex se queda con la coincidencia más
larga.

**Literal.** Un comodín codificado no es comodín: `%2A` es un `*` de verdad. Por eso la
expansión se hace sobre el texto TODAVÍA CODIFICADO, antes de `resuelve()`: una vez
descodificados, `%2A` y `*` ya no se distinguen. (Las comillas NO lo hacen literal: el
léxico las quita igual en un valor de propiedad que en un destino, y no sabe cuál es.)

**Qué hace cada orden** está en una sola tabla, `reglasDePatron()` en `shell_patterns.cpp`:

| política | órdenes | qué hace |
|---|---|---|
| filtra | `ls` | el ÚLTIMO tramo filtra las filas del listado de su padre (`ls -d`, no la shell); un tramo intermedio multiplica los destinos |
| uno | `cd`, `send`, `diff` | solo si casa exactamente uno; en `send` el último tramo del destino puede no existir aún (`send tank/cop*/nuevo`: el patrón elige la madre) |
| varios | `get`, `info`, `status`, `history`, `holds`, `schedules`, `overview`, `probe`, `log`, `jobs`, `peers`, `devices`, `refresh`, `connect`, `disconnect` | cada destino; las tablas se juntan en una con la columna DESTINO (`target` en tsv/json) |
| varios-modifica | `destroy`, `set`, `inherit`, `mount`, `unmount`, `hold`, `release`, `scrub`, `install-daemon`, `install-package` | patrón SOLO en el último tramo y en la clase de pieza que la orden permita (`destroy`: hijo, snapshot o bookmark); la lista exacta SIEMPRE, confirmación salvo `-y` —en `destroy`, escribiendo cuántos son, y sin pregunta con `-n`—, `--check` para verla sin tocar nada |

Las que no están en la tabla rechazan un patrón en el destino. Sin coincidencias es un
error, nunca se pasa el patrón tal cual a la orden.

### Copiar: `cp` y `rsync` (fase 2)

La regla del sistema operativo: **el origen puede casar con varios; el destino solo vale
si casa con UNO**. Un tramo literal detrás de un comodín tiene que existir (`alfa/*/x.log`
da solo las rutas donde hay un `x.log`), y `*` no saca los ficheros ocultos de `+content`
ni de una ruta local, como la shell.

- **`cp`**: cada origen se copia por separado al mismo destino, con la lista a la vista y
  un resumen `N bien, M fallaron`. Se niega ANTES de copiar nada si dos orígenes llegarían
  con el mismo nombre (`d1/y.log` y `d2/y.log`) o si hay `--as` con varios. El origen puede
  ser una ruta local con comodines (`cp /var/log/*.log tank`).
- **`rsync` con comodines en `+content`**: todas las rutas en UNA orden, y cada una
  aterriza **con su nombre** —`rsync tank/copia --from tank+content/s*` deja `copia/s1`,
  `copia/s2`—, igual que `rsync -a src/s* dst/`. Por eso ahí `--delete` sí vale: solo
  borra dentro de cada uno.
- **`rsync` con llaves solas** (`+content/{a,b}`): lo de siempre, el CONTENIDO de cada uno
  volcado en el destino. Con `--delete` y varios se niega.
- **`rsync` con patrón en el dataset de origen** (`--from tank/{a,b}`): un rsync por
  dataset al mismo destino; con `--delete` se niega, porque cada pasada borraría lo que
  dejó la anterior. Patrón en el dataset Y en `+content` a la vez: se niega.

**Un fichero suelto entre máquinas.** El árbol entre agentes solo sabía mandar
directorios: `cp f.txt otra-maquina` fallaba con «no es un directorio» después de haber
creado en el destino un directorio llamado `f.txt`. Ahora el agente de origen manda un
fichero como un árbol de una sola entrada que cuelga de su directorio, y el cliente lo
detecta antes de preparar nada (`esFicheroEn`). El receptor no cambia. Un `--as` que
renombre un fichero entre máquinas se rechaza: el árbol lleva el nombre tal cual.
