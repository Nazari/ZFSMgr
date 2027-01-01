# `zfsm://` — nombrar cualquier elemento del árbol

## La forma

```
zfsm://<conexión>[/<pool>[/<dataset>][@snapshot|#bookmark]][+<sección>[/<detalle>]]
```

**Una regla:** antes de `+` está el objeto ZFS; después de `+`, la ruta *dentro* de ese
objeto, con los mismos nombres que se ven en el árbol. El objeto ZFS se escribe como lo
escribe ZFS: `@` para un snapshot y `#` para un bookmark.

```
zfsm://unibody                                    la conexión
zfsm://unibody+daemon                             su pestaña Daemon (solo nombra)
zfsm://unibody/sback                              el pool, que TAMBIÉN es un dataset
zfsm://unibody/sback@antes                        su snapshot
zfsm://unibody/sback/user                         un dataset
zfsm://unibody/sback/user@ayer                    un snapshot
zfsm://unibody/sback/user#base                    un bookmark
zfsm://unibody/sback/user+properties/compression  una propiedad
zfsm://unibody/sback/user+permissions             sus permisos
zfsm://unibody/sback/user+content/docs/a.pdf      un fichero dentro
zfsm://unibody+path/etc/hosts                     una ruta cualquiera de la máquina
```

**Por qué `+` y no `#`.** La marca de sección fue `#` hasta 2027-01-01, y se cambió por dos
motivos: `#` es la marca que ZFS usa para un bookmark (`pool/ds#marca`), y al principio de
una palabra bash, zsh y PowerShell leen `#` como un comentario, así que
`zfsmgr-cli ls #path/etc` perdía su argumento sin decir nada. `+` no puede ir en un nombre de
ZFS y no significa nada para esas shells.

## Por qué así

Casi nada está inventado, y es deliberado: **un nombre ZFS ya es una ruta separada por
`/`** y **un snapshot ya usa `@`** (y un bookmark, `#`). Lo único que se decide aquí es que la **conexión es
la autoridad** —el «dónde», que es para lo que la autoridad existe en una URL— y que el
primer tramo de la ruta es el pool.

La sección carga con todo lo que está «dentro» —propiedades, permisos, ficheros— porque
eso es lo que un fragmento significa en cualquier URL. Se descartó `$propiedad` como
marcador aparte: habría tres formas de decir «dentro de esto» en vez de una, y se recuerda
mejor una regla que tres.

Se descartó `<conexión>::<dataset>` por lo mismo: si la conexión es la autoridad, el
separador ya lo pone la URL, y `::` en una autoridad recuerda a IPv6, que es justo donde
confunde.

### Lo que sale gratis por seguir el estándar

- **Espacios y caracteres raros.** ZFS admite espacios en los nombres; `%20` ya es la
  respuesta.
- **Referencias relativas.** Estando «en» una conexión, `sback/user` se resuelve solo: es
  lo que usa el modo interactivo del CLI (`docs/diseno_tecnico_cli_interactivo.md`).
- **Todo el mundo sabe leerlas.**

## Un pool es un dataset

No hay clase «pool» aparte, y no es un olvido. En ZFS el pool **es** un dataset:
`zfs list sback` lo devuelve y `zfs snapshot winpool@snap1` funciona —comprobado contra
una máquina real—. Tenerlo como clase distinta era una mentira del modelo, y además
impedía nombrar el snapshot de un pool, que es un caso normal.

Las clases son **conexión, dataset, snapshot y bookmark**. Para saber si un dataset es la raíz de su
pool está `esRaizDePool()`, sin fingir que sea otra cosa.

## Todo lo público va en inglés

**Los literales** —`content`, `properties`, `permissions`, `path`, `info`, `daemon`—, **la
API** —`connection`, `section`, `detail`, `bookmark`, `isPoolRoot()`, `zfsName()`— y **los
nombres de campo que saca `url parse`**, porque un guion que haga `grep dataset` depende de
ellos.

### Por qué los literales

Aunque el árbol se vea en español o en inglés: una URL es un **identificador**, no texto para leer. Si el literal dependiera del idioma
de quien la escribió, la misma cosa tendría tres nombres y ninguno serviría para guardarla
ni compararla.

## Decisiones del analizador

**Estricto con lo que puede ocultar un fallo, tolerante con lo que no.**

Rechaza: otro esquema, conexión vacía, `@` sin nombre, dos `@`, `/` dentro del snapshot, un
snapshot o un bookmark sin dataset (colgando de la conexión), `#` sin nombre, `#` o `/`
dentro del bookmark, snapshot y bookmark a la vez (`ds@a#b`), un bookmark con una sección
que no sea `+properties`, tramo vacío (`a//b`), `+` sin sección, y codificación por-ciento
inválida o a medias. El snapshot de un POOL sí vale: `zfsm://m/tank@x`.

Acepta: una **sección desconocida** —el árbol puede ganar pestañas y no se va a tocar este
fichero cada vez—, una **barra final** —quien copia del árbol la arrastra sin querer—, y
mayúsculas en el esquema y la sección.

Dos que merecen explicación:

- **Un `%` suelto es un error, no un `%` literal.** Si se dejara pasar, `100%` y `100%41`
  significarían cosas distintas según el humor del analizador.
- **`+` sin nada detrás se rechaza** en vez de ignorarse: es un error de quien escribe, y
  tragárselo daría por buena una URL que no nombra lo que su autor creía.

**Ida y vuelta garantizada:** `parse(format(x)) == x` para toda URL válida, con caso de
prueba. Es lo que impide que las dos mitades se separen con el tiempo. `formatZfsmUrl`
devuelve la forma **canónica**, que es la que hay que guardar o comparar — no la tecleada.

## Estado

El análisis está en `src/commands/zfsmurl.{h,cpp}`, con sus casos en `tests/base_test.cpp`.
Una orden del CLI lo enseña sin tocar ninguna máquina:

```
zfsmgr-cli url parse "zfsm://unibody/sback/user@ayer+content/docs/a.pdf"
```

Su salida es campo/valor con nombres estables en inglés. `text` y `tsv` son aquí la MISMA
salida —no hay columnas que alinear ni encabezado que quitar—, pero `--format json` sí
cambia algo: `detail` es una lista, que en campo/valor sale como varias líneas con la
misma clave, y `pool_root` es un booleano que en campo/valor solo aparece cuando es
cierto. En json están todas las claves —`kind`, `connection`, `pool`, `pool_root`,
`dataset`, `snapshot`, `bookmark`, `zfs_name`, `section`, `detail`, `canonical`—, con `null`
donde no hay valor y `[]` en `detail`. `kind` es `connection`, `dataset`, `snapshot` o
`bookmark`.

**Resolver** —ir a buscar lo que la URL nombra— lo hace el intérprete del CLI encima de esta
estructura (`resuelve()` en `src/cli/shell_core.cpp`): rutas relativas, las secciones
que entiende —`content`, `path`, `properties` y `permissions`; `info` y `daemon` el
analizador las acepta pero el intérprete las rechaza— y qué órdenes
aceptan un bookmark (`ls`, `info`, `create`, `destroy`; `send` lo toma en `--base #marca`).
