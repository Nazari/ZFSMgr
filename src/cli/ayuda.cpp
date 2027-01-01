#include "ayuda.h"

#include "zfsprops.h"

#include "strutil.h"
#include "tr.h"

#include <cstdio>
#include <cstring>
#include <map>

namespace zfsmgr::cli {
namespace {

namespace B = zfsmgr::base;

// El ancho de la columna de la izquierda. Fijo y no calculado sobre la orden más larga:
// con `create <pool> <dispositivo>...` la columna se comería media pantalla y todo lo
// demás quedaría desplazado por una sola línea.
constexpr int kColumna = 34;

// Cuántas COLUMNAS ocupa un texto. Contando caracteres, no bytes: «instantánea» tiene
// tildes, y alinear por bytes descuadra justo las descripciones en castellano — es el mismo
// error que ya apareció al imprimir tablas.
std::size_t anchoVisible(const std::string& s) {
    std::size_t n = 0;
    for (const char c : s) {
        if ((static_cast<unsigned char>(c) & 0xC0) != 0x80) {
            ++n;
        }
    }
    return n;
}

// Parte un texto en líneas que quepan, sin cortar palabras.
//
// Un salto de línea ESCRITO se respeta y empieza renglón. Sin esto, un ejemplo de dos
// líneas dentro de una explicación se fundía con la prosa y salía con la sangría rota, que
// es justo lo contrario de lo que un ejemplo viene a hacer.
std::vector<std::string> parte(const std::string& texto, std::size_t ancho) {
    if (texto.find('\n') != std::string::npos) {
        std::vector<std::string> lineas;
        for (const std::string& trozo : B::split(texto, "\n", false)) {
            for (const std::string& l : parte(trozo, ancho)) {
                lineas.push_back(l);
            }
        }
        return lineas;
    }
    std::vector<std::string> lineas;
    std::string actual;
    for (const std::string& palabra : B::split(texto, " ", true)) {
        if (!actual.empty() && anchoVisible(actual) + 1 + anchoVisible(palabra) > ancho) {
            lineas.push_back(actual);
            actual.clear();
        }
        if (!actual.empty()) {
            actual += " ";
        }
        actual += palabra;
    }
    if (!actual.empty()) {
        lineas.push_back(actual);
    }
    if (lineas.empty()) {
        lineas.push_back(std::string());
    }
    return lineas;
}

// Una entrada: a la izquierda la invocación, a la derecha la explicación partida. Si la
// izquierda se pasa de la columna, la explicación baja a la línea siguiente en vez de
// empujarla: descuadrar una fila es peor que gastar un renglón.
void fila(const std::string& izquierda, const std::string& derecha, int sangria, int ancho) {
    const std::size_t hueco = static_cast<std::size_t>(kColumna - sangria);
    const std::size_t anchoDer =
        static_cast<std::size_t>(ancho > kColumna + 20 ? ancho - kColumna - 1 : 40);
    const std::vector<std::string> trozos = parte(derecha, anchoDer);
    const std::string margen(static_cast<std::size_t>(sangria), ' ');
    if (anchoVisible(izquierda) >= hueco) {
        std::fprintf(stderr, "%s%s\n", margen.c_str(), izquierda.c_str());
        for (const std::string& t : trozos) {
            if (!t.empty()) {
                std::fprintf(stderr, "%*s%s\n", kColumna, "", t.c_str());
            }
        }
        return;
    }
    std::fprintf(stderr, "%s%s%*s%s\n", margen.c_str(), izquierda.c_str(),
                 static_cast<int>(hueco - anchoVisible(izquierda)), "",
                 trozos.empty() ? "" : trozos.front().c_str());
    for (std::size_t i = 1; i < trozos.size(); ++i) {
        std::fprintf(stderr, "%*s%s\n", kColumna, "", trozos[i].c_str());
    }
}

// La línea que enumera las banderas del mandato original. Se genera de la lista, no se
// escribe a mano: si se escribiera, sería una segunda copia que se separa de lo que el
// programa acepta de verdad —que es exactamente el fallo que estas listas vienen a quitar—.
std::string lineaDeNativas(const Orden& o) {
    if (o.nativas.empty()) {
        return {};
    }
    return T("t_admite_nativas", "Admite además las banderas del mandato original. Las cortas "
             "sin valor se pueden agrupar, como en OpenZFS: «-wLec» es «-w -L -e -c».");
}

// Cada bandera nativa con lo que hace, una por renglón.
//
// Antes salían todas apelmazadas en una línea —«-D -L -P -b -c…»—, que dice cuáles se
// aceptan y ninguna otra cosa: para saber qué hace cada una había que ir al manual de
// OpenZFS, y entonces la ayuda no servía de nada donde más falta hace.
void imprimeNativas(const Orden& o, int ancho) {
    for (const Nativa& n : o.nativas) {
        const std::string forma = std::string(n.forma) + (n.valor ? " <v>" : "");
        fila(forma, T(n.que.clave, n.que.es), 6, ancho);
    }
}

void imprimeOrden(const Orden& o, int ancho, bool conDetalle) {
    const std::string uso =
        std::string(o.nombre)
        + (o.uso.es && *o.uso.es ? " " + T(o.uso.clave, o.uso.es) : std::string());
    fila(uso, T(o.resumen.clave, o.resumen.es), 2, ancho);
    // Los parámetros van DEBAJO y tabulados, uno por línea. Metidos en la misma línea que
    // la orden, una con cinco opciones ocupaba tres renglones sin que se viera cuál es
    // cuál.
    for (const Parametro& p : o.params) {
        fila(T(p.forma.clave, p.forma.es), T(p.que.clave, p.que.es), 6, ancho);
    }
    // El `--on <url>` universal, GENERADO: vale en toda orden que actúe sobre un sitio.
    //
    // Estaba solo en el pie de la ayuda general, así que quien buscaba «cómo le digo a
    // `breakdown` que actúe sobre otro dataset» miraba `help breakdown`, no lo veía, y
    // concluía —razonablemente— que la orden depende del sitio donde uno esté. Escribirlo
    // en las 47 fichas a mano sería copiarlo 47 veces; sale de si la orden tiene objetivo.
    // Salvo que la orden YA la documente por su cuenta: `clone` explica «--from <@inst>»
    // como «cuál se clona», y debajo salía la línea genérica diciendo que «--from» es lo
    // mismo que «--on». Las dos son ciertas y juntas se leen como una contradicción.
    bool yaLaDice = false;
    for (const Parametro& par : o.params) {
        const std::string forma = T(par.forma.clave, par.forma.es);
        if (forma.find("--on") != std::string::npos || forma.find("--from") != std::string::npos) {
            yaLaDice = true;
        }
    }
    if (conDetalle && !yaLaDice && o.objetivo != Objetivo::None_) {
        fila(T("t_on_url_generado", "--on <url>"),
             T("t_on_url_generado_q", "Sobre QUÉ actúa. Sin ella, el sitio actual. «--from» es "
               "lo mismo."),
             6, ancho);
    }
    if (conDetalle) {
        const std::string nativas = lineaDeNativas(o);
        if (!nativas.empty()) {
            std::fprintf(stderr, "\n");
            for (const std::string& t :
                 parte(nativas, static_cast<std::size_t>(ancho > 24 ? ancho - 4 : 60))) {
                std::fprintf(stderr, "  %s\n", t.c_str());
            }
            imprimeNativas(o, ancho);
        }
        for (const Texto& d : o.detalle) {
            std::fprintf(stderr, "\n");
            for (const std::string& t :
                 parte(T(d.clave, d.es), static_cast<std::size_t>(ancho > 24 ? ancho - 4 : 60))) {
                std::fprintf(stderr, "  %s\n", t.c_str());
            }
        }
        // How a place is NAMED, generated like `--on`: every command that acts on a place
        // takes it in the three forms, and a help page showing only the relative one reads
        // as «this only works from where you are».
        if (o.objetivo != Objetivo::None_) {
            std::fprintf(stderr, "\n");
            for (const std::string& t :
                 parte(T("t_ayuda_tres_formas",
                         "Los nombres y destinos se escriben de tres formas: relativos al sitio "
                         "actual («tank/datos», «..»), absolutos desde la raíz "
                         "(«/conexión/tank/datos») o como URL completa "
                         "(«zfsm://conexión/tank/datos»). Las dos últimas valen estés donde "
                         "estés."),
                       static_cast<std::size_t>(ancho > 24 ? ancho - 4 : 60))) {
                std::fprintf(stderr, "  %s\n", t.c_str());
            }
        }
        // Los ejemplos van los ÚLTIMOS, y a propósito: quien ya sabe qué hace la orden baja
        // hasta aquí y copia una línea; quien no, ha leído antes el porqué. Al revés, el
        // detalle quedaría detrás de un bloque que invita a dejar de leer.
        const std::vector<Ejemplo>& ejs = ejemplosDe(o.nombre);
        if (!ejs.empty()) {
            std::fprintf(stderr, "\n  %s\n", TC("t_ejemplos_cab", "Ejemplos:"));
            // El formato se decide POR ORDEN y no por línea. En dos columnas mientras
            // quepan todas; si UNA se sale, van todas a dos renglones. Mezclar los dos
            // formatos dentro de una misma orden —que es lo que sale de decidirlo línea a
            // línea— deja un bloque en escalera donde no se ve cuál explica a cuál:
            // `rsync` tiene siete ejemplos y seis se pasan.
            bool cabenTodas = true;
            for (const Ejemplo& e : ejs) {
                cabenTodas = cabenTodas && anchoVisible(e.orden) < static_cast<std::size_t>(kColumna - 4);
            }
            for (const Ejemplo& e : ejs) {
                if (cabenTodas) {
                    fila(e.orden, T(e.que.clave, e.que.es), 4, ancho);
                    continue;
                }
                std::fprintf(stderr, "    %s\n", e.orden);
                for (const std::string& t : parte(T(e.que.clave, e.que.es),
                                                  static_cast<std::size_t>(ancho > 32 ? ancho - 8 : 52))) {
                    std::fprintf(stderr, "        %s\n", t.c_str());
                }
            }
        }
    }
}

// Las banderas de `zfs send`, tomadas de la capa base.
//
// Copiarlas aquí sería tener dos listas: la que el intérprete acepta y la que el daemon
// deja pasar. Se desincronizarían en el primer cambio, y la que manda es la del daemon,
// así que el usuario vería aceptada una bandera que luego muere al otro lado.
std::vector<Nativa> nativasDeSend() {
    std::vector<Nativa> out;
    for (const auto& b : zfsmgr::base::zfsprops::sendFlagCatalog()) {
        out.push_back({b.form, b.value, {b.key, b.what}});
    }
    return out;
}

// Los ejemplos, uno por opción. Ver `Ejemplo` en la cabecera para el porqué del
// reparto —la orden sin traducir, el comentario traducido— y de la prueba que los ata
// al catálogo.
const std::map<std::string, std::vector<Ejemplo>> kEjemplos = {
    {"cd",
     {
      {"cd tank/datos",
       {"t_ej_cd_1", "baja a un hijo por ruta relativa"}},
      {"cd ..",
       {"t_ej_cd_2", "sube un nivel"}},
      {"cd -",
       {"t_ej_cd_3", "vuelve al sitio anterior"}},
      {"cd /nas/tank",
       {"t_ej_cd_4", "absoluta: el primer tramo nombra una conexión"}},
      {"cd ./nas",
       {"t_ej_cd_5", "un hijo que se llama como una conexión"}},
     }},
    {"pwd",
     {
      {"pwd",
       {"t_ej_pwd_1", "la URL de donde se está"}},
     }},
    {"ls",
     {
      {"ls",
       {"t_ej_ls_1", "lo que cuelga de aquí"}},
      {"ls tank/datos",
       {"t_ej_ls_2", "otro sitio, sin moverse"}},
      {"ls +content",
       {"t_ej_ls_3", "los ficheros de dentro"}},
      {"ls +content/fotos/2024",
       {"t_ej_ls_4", "solo ese subárbol"}},
      {"ls zfsm://server+path/var/log",
       {"t_ej_ls_path", "una ruta cualquiera de la máquina, fuera de ZFS"}},
      {"ls +properties",
       {"t_ej_ls_5", "todas las propiedades"}},
      {"ls +properties/compression",
       {"t_ej_ls_6", "una sola propiedad"}},
      {"ls +permissions",
       {"t_ej_ls_7", "los permisos delegados"}},
      {"ls tank/datos#base",
       {"t_ej_ls_bookmark", "el detalle de un bookmark"}},
      {"ls --on zfsm://nas/tank",
       {"t_ej_ls_8", "el listado de otra máquina"}},
      {"ls zfsm://casa/tank+properties --pool",
       {"t_ej_ls_pool", "las propiedades del pool: ashift, autotrim, health…"}},
      {"ls -r --format json",
       {"t_ej_ls_r", "el árbol entero de una vez, para un programa"}},
     }},
    {"info",
     {
      {"info",
       {"t_ej_info_1", "qué hay aquí y cómo está su daemon"}},
      {"info --on zfsm://winbox",
       {"t_ej_info_2", "el estado de otra máquina"}},
     }},
    {"create",
     {
      {"create datos",
       {"t_ej_create_1", "un dataset hijo, estando en un pool"}},
      {"create datos compression=zstd atime=off",
       {"t_ej_create_2", "el hijo, ya con sus propiedades"}},
      {"create @ayer",
       {"t_ej_create_3", "un snapshot del dataset actual"}},
      {"create @ayer -r",
       {"t_ej_create_4", "y de todos sus descendientes"}},
      {"create #base --on tank/datos@ayer",
       {"t_ej_create_bookmark", "un bookmark de ese snapshot"}},
      {"create tank sda sdb",
       {"t_ej_create_5", "un pool sobre dos discos"}},
      {"create /nas/tank /dev/sda /dev/sdb",
       {"t_ej_create_abs", "el mismo pool en nas, desde cualquier sitio"}},
      {"create zfsm://nas/tank mirror /dev/disk/by-id/ata-A /dev/disk/by-id/ata-B",
       {"t_ej_create_url", "con la URL completa, en espejo y con los nombres estables de los discos"}},
      {"create /nas/tank/datos compression=zstd",
       {"t_ej_create_abs_ds", "un dataset en otra máquina, por su ruta absoluta"}},
      {"create tank mirror sda sdb -o ashift=12 -O compression=zstd",
       {"t_ej_create_6", "en espejo, con propiedades del pool y de su raíz"}},
      {"create tank sda --mountpoint /mnt/tank",
       {"t_ej_create_7", "el pool montado donde uno diga"}},
      {"create tank sda -f",
       {"t_ej_create_8", "aunque el disco parezca en uso"}},
      {"create tank mirror sda sdb --opts-as zfsm://nas/tank",
       {"t_ej_create_opts_as", "con las opciones de otro pool: antes de crearlo, deja la orden escrita con ellas"}},
      {"create server --name Servidor --type SSH --host server.local --port 22 --user admin --key ~/.ssh/id_ed25519 --os linux",
       {"t_ej_create_9", "todo lo que define una conexión SSH"}},
      {"create laptop --type SSH --host laptop.local --user admin --sudo --password-fd 3",
       {"t_ej_create_10", "la que necesita elevar; la contraseña por descriptor"}},
      {"create nas --type SSH --host nas.local --user admin --family ipv6",
       {"t_ej_create_family", "una máquina a la que solo se llega por IPv6"}},
      {"create casa --type LOCAL",
       {"t_ej_create_11", "esta misma máquina"}},
     }},
    {"destroy",
     {
      {"destroy tank/pruebas",
       {"t_ej_destroy_1", "el dataset, preguntando antes"}},
      {"destroy @ayer",
       {"t_ej_destroy_2", "solo ese snapshot"}},
      {"destroy tank/pruebas -r",
       {"t_ej_destroy_3", "con sus descendientes"}},
      {"destroy tank/pruebas -R",
       {"t_ej_destroy_4", "y además los clones que dependan de ellos"}},
      {"destroy tank/pruebas -f",
       {"t_ej_destroy_5", "aunque esté montado"}},
      {"destroy tank/pruebas -r -n",
       {"t_ej_destroy_n", "ensayo: qué se llevaría, sin borrar nada"}},
      {"destroy tank/datos#base",
       {"t_ej_destroy_bookmark", "un bookmark: el dataset y sus snapshots no se tocan"}},
      {"destroy +content/viejo.log",
       {"t_ej_destroy_6", "un fichero del dataset donde estás"}},
      {"destroy -r tank/pruebas+content/tmp",
       {"t_ej_destroy_7", "un directorio del dataset, con todo lo que tenga dentro"}},
     }},
    {"devices",
     {
      {"devices",
       {"t_ej_devices_1", "todos los discos, con la columna OCUPADO"}},
      {"devices --free",
       {"t_ej_devices_2", "solo los que no están en uso"}},
      {"devices --on zfsm://laptop",
       {"t_ej_devices_3", "los de otra máquina"}},
     }},
    {"labelclear",
     {
      {"labelclear /dev/sda9",
       {"t_ej_labelclear_1", "la etiqueta vieja que deja un pool que ya no existe"}},
      {"labelclear /dev/sdb1 -f --on zfsm://server",
       {"t_ej_labelclear_2", "la de un pool exportado, en otra máquina"}},
     }},
    {"edit",
     {
      {"edit --name Servidor",
       {"t_ej_edit_1", "cambia el nombre visible"}},
      {"edit --host 192.168.1.20 --port 2222",
       {"t_ej_edit_2", "cómo se llega a la máquina"}},
      {"edit --user admin --key ~/.ssh/id_ed25519",
       {"t_ej_edit_3", "el usuario y la clave SSH"}},
      {"edit --type SSH --os linux",
       {"t_ej_edit_4", "el tipo de conexión y su sistema"}},
      {"edit --sudo",
       {"t_ej_edit_5", "marca que la máquina necesita elevar"}},
      {"edit --no-sudo",
       {"t_ej_edit_6", "y lo quita"}},
      {"edit --family ipv4",
       {"t_ej_edit_family", "ssh solo por IPv4"}},
      {"edit --no-key",
       {"t_ej_edit_no_key", "sin clave SSH: entra con contraseña"}},
      {"edit --addresses freeb,192.168.122.119",
       {"t_ej_edit_addresses", "por su nombre, y si no responde, por la IP"}},
      {"edit --host 100.69.204.24 --keep-password",
       {"t_ej_edit_keep_pw", "otra dirección, sin tocar la contraseña"}},
      {"edit casa --user admin --password",
       {"t_ej_edit_7", "las credenciales de sudo de esta máquina"}},
      {"edit laptop --password-fd 3",
       {"t_ej_edit_8", "la contraseña por descriptor"}},
     }},
    {"connect",
     {
      {"connect winbox",
       {"t_ej_connect_1", "vuelve a usar esa conexión"}},
      {"connect",
       {"t_ej_connect_2", "la del sitio actual"}},
     }},
    {"disconnect",
     {
      {"disconnect winbox",
       {"t_ej_disconnect_1", "la aparta sin borrarla"}},
     }},
    {"refresh",
     {
      {"refresh",
       {"t_ej_refresh_1", "suelta túnel, TLS y castigos de aquí"}},
      {"refresh --on zfsm://nas",
       {"t_ej_refresh_2", "los de otra máquina"}},
     }},
    {"rename",
     {
      {"rename archivo",
       {"t_ej_rename_1", "el dataset pasa a llamarse así, en su mismo padre"}},
      {"rename datos2 --on zfsm://casa/tank/datos",
       {"t_ej_rename_2", "sin moverse de sitio"}},
      {"rename zfsm://casa/tank/datos tank/archivo",
       {"t_ej_rename_3", "a otro padre: con barra, el dataset se nombra delante"}},
     }},
    {"mount",
     {
      {"mount",
       {"t_ej_mount_1", "monta el dataset actual"}},
      {"mount -f",
       {"t_ej_mount_2", "aunque el punto de montaje no esté vacío"}},
     }},
    {"unmount",
     {
      {"unmount",
       {"t_ej_unmount_1", "lo desmonta"}},
      {"unmount -f",
       {"t_ej_unmount_2", "aunque haya algo abierto dentro"}},
     }},
    {"promote",
     {
      {"promote",
       {"t_ej_promote_1", "el clon actual deja de depender de su origen"}},
      {"promote --on zfsm://casa/tank/copia",
       {"t_ej_promote_2", "sobre otro clon"}},
     }},
    {"get",
     {
      {"get",
       {"t_ej_get_1", "todas las propiedades"}},
      {"get compression",
       {"t_ej_get_2", "una sola"}},
      {"get quota --on zfsm://nas/tank/docs",
       {"t_ej_get_3", "la de otro dataset, sin moverse"}},
     }},
    {"inherit",
     {
      {"inherit compression",
       {"t_ej_inherit_1", "vuelve a heredar la compresión del padre"}},
      {"inherit -r atime relatime",
       {"t_ej_inherit_2", "dos propiedades, también en los descendientes"}},
     }},
    {"set",
     {
      {"set compression=zstd",
       {"t_ej_set_1", "una propiedad"}},
      {"set quota=100G reservation=10G",
       {"t_ej_set_2", "varias de una vez"}},
      {"set mountpoint=/mnt/datos",
       {"t_ej_set_3", "dónde se monta"}},
     }},
    {"load-key",
     {
      {"load-key",
       {"t_ej_load_key_1", "pide la frase y carga la clave"}},
      {"load-key --on ..",
       {"t_ej_load_key_2", "la del dataset de arriba, sin moverse"}},
      {"load-key --password-fd 3",
       {"t_ej_load_key_3", "la frase por descriptor, para un guion"}},
     }},
    {"unload-key",
     {
      {"unload-key",
       {"t_ej_unload_key_1", "descarga la clave: el dataset queda bloqueado"}},
     }},
    {"schedule",
     {
      {"schedule --daily 7",
       {"t_ej_schedule_1", "guarda siete diarias"}},
      {"schedule --hourly 24 --daily 7 --weekly 4 --monthly 12 --yearly 2",
       {"t_ej_schedule_2", "todas las cadencias a la vez"}},
      {"schedule --daily 7 --recursive",
       {"t_ej_schedule_3", "también a los descendientes"}},
      {"schedule --no-recursive",
       {"t_ej_schedule_4", "solo a este dataset"}},
      {"schedule --daily 7 --to zfsm://nas/tank/copia --level",
       {"t_ej_schedule_5", "y nivela contra otra máquina"}},
      {"schedule --daily 30 --origin zfsm://server/tank/datos",
       {"t_ej_schedule_origin", "en la máquina de copia: trae y guarda 30 diarias de ese dataset"}},
      {"schedule --no-origin",
       {"t_ej_schedule_no_origin", "deja de traer"}},
      {"schedule --pullers",
       {"t_ej_schedule_pullers", "en el origen: quién trae copias de este dataset"}},
      {"schedule --release-puller zfsmgr-pull:<uid>:tank/datos",
       {"t_ej_schedule_release", "suelta la base de una copia que ya no volverá"}},
      {"schedule run",
       {"t_ej_schedule_10", "la pasada de este dataset, ahora"}},
      {"schedule run --wait",
       {"t_ej_schedule_12", "y espera a que acabe la nivelación"}},
      {"schedule status -a",
       {"t_ej_schedule_11", "el estado de todas las programaciones"}},
      {"schedule --level",
       {"t_ej_schedule_6", "nivelar tras cada snapshot"}},
      {"schedule --no-level",
       {"t_ej_schedule_7", "y dejar de hacerlo"}},
      {"schedule --no-to",
       {"t_ej_schedule_13", "sin destino: deja de nivelar contra otra máquina"}},
      {"schedule --off",
       {"t_ej_schedule_8", "la apaga conservando lo puesto"}},
      {"schedule --clear",
       {"t_ej_schedule_9", "la borra: como si nunca la hubiera habido"}},
     }},
    {"schedules",
     {
      {"schedules",
       {"t_ej_schedules_1", "lo programado en esta máquina"}},
      {"schedules -a",
       {"t_ej_schedules_2", "en todas las conexiones"}},
     }},
    {"overview",
     {
      {"overview",
       {"t_ej_overview_1", "cómo está esta máquina"}},
      {"overview -a",
       {"t_ej_overview_2", "cómo están todas, con los avisos al final"}},
      {"overview -a --format json",
       {"t_ej_overview_3", "lo mismo para un programa: lo que enseña un panel de estado"}},
     }},
    {"probe",
     {
      {"probe zfsm://unib",
       {"t_ej_probe_1", "si la conexión funciona: sistema, sudo, OpenZFS y daemon"}},
      {"probe",
       {"t_ej_probe_2", "la conexión en la que estás"}},
     }},
    {"change-key",
     {
      {"change-key",
       {"t_ej_change_key_1", "pide la frase nueva sin eco"}},
      {"change-key --password-fd 3",
       {"t_ej_change_key_2", "la frase nueva por descriptor"}},
     }},
    {"rollback",
     {
      {"rollback @ayer",
       {"t_ej_rollback_1", "vuelve el dataset a ese snapshot"}},
      {"rollback @ayer -r",
       {"t_ej_rollback_2", "descartando las posteriores"}},
      {"rollback",
       {"t_ej_rollback_3", "estando ya en el snapshot"}},
     }},
    {"clone",
     {
      {"clone recuperado",
       {"t_ej_clone_1", "cuelga del dataset del snapshot actual"}},
      {"clone tank/recuperado",
       {"t_ej_clone_2", "con nombre completo, en otro sitio del pool"}},
      {"clone tank/recuperado --from /casa/tank/datos@ayer",
       {"t_ej_clone_3", "desde cualquier sitio"}},
      {"clone tank/a/recuperado compression=zstd -p -u",
       {"t_ej_clone_props", "con propiedades propias, y sus padres si faltan"}},
     }},
    {"holds",
     {
      {"holds",
       {"t_ej_holds_1", "los holds del snapshot actual"}},
      {"holds tank/datos@ayer",
       {"t_ej_holds_2", "las de otra"}},
     }},
    {"hold",
     {
      {"hold antes-de-migrar",
       {"t_ej_hold_1", "impide borrarla hasta soltarla"}},
      {"hold antes-de-migrar -r",
       {"t_ej_hold_2", "también en los descendientes"}},
     }},
    {"release",
     {
      {"release antes-de-migrar",
       {"t_ej_release_1", "quita el hold"}},
      {"release antes-de-migrar -r",
       {"t_ej_release_2", "y la de los descendientes"}},
     }},
    {"diff",
     {
      {"diff @hoy",
       {"t_ej_diff_1", "qué cambió entre el sitio actual y esa"}},
      {"diff @hoy --from @ayer",
       {"t_ej_diff_2", "entre dos snapshots concretos"}},
     }},
    {"status",
     {
      {"status",
       {"t_ej_status_1", "el pool donde se está"}},
      {"status tank",
       {"t_ej_status_2", "un pool por su nombre"}},
     }},
    {"history",
     {
      {"history tank",
       {"t_ej_history_1", "qué se le ha hecho al pool y cuándo"}},
     }},
    {"scrub",
     {
      {"scrub tank",
       {"t_ej_scrub_1", "arranca la verificación"}},
      {"scrub tank pause",
       {"t_ej_scrub_2", "la pausa"}},
      {"scrub tank stop",
       {"t_ej_scrub_3", "la detiene"}},
     }},
    {"trim",
     {
      {"trim --on tank",
       {"t_ej_trim_1", "el pool entero"}},
      {"trim sda --on tank",
       {"t_ej_trim_2", "solo ese vdev"}},
      {"trim pause --on tank",
       {"t_ej_trim_3", "lo pausa"}},
      {"trim stop --on tank",
       {"t_ej_trim_4", "lo detiene"}},
     }},
    {"initialize",
     {
      {"initialize --on tank",
       {"t_ej_initialize_1", "el pool entero"}},
      {"initialize sda --on tank",
       {"t_ej_initialize_2", "solo ese vdev"}},
      {"initialize pause --on tank",
       {"t_ej_initialize_3", "lo pausa"}},
      {"initialize stop --on tank",
       {"t_ej_initialize_4", "lo detiene"}},
     }},
    {"clear",
     {
      {"clear --on tank",
       {"t_ej_clear_1", "pone a cero los errores del pool"}},
      {"clear sda --on tank",
       {"t_ej_clear_2", "solo los de ese vdev"}},
     }},
    {"flush",
     {
      {"flush tank",
       {"t_ej_flush_1", "fuerza la escritura de lo pendiente"}},
     }},
    {"upgrade",
     {
      {"upgrade tank",
       {"t_ej_upgrade_1", "sube la versión del pool; no se puede deshacer"}},
     }},
    {"reguid",
     {
      {"reguid tank",
       {"t_ej_reguid_1", "cambia el identificador único del pool"}},
     }},
    {"export",
     {
      {"export tank",
       {"t_ej_export_1", "lo desmonta y lo suelta"}},
      {"export tank -f",
       {"t_ej_export_2", "aunque algo lo tenga ocupado"}},
     }},
    {"import",
     {
      {"import tank",
       {"t_ej_import_1", "lo importa con su nombre"}},
      {"import tank --as tank2",
       {"t_ej_import_2", "con otro nombre"}},
      {"import tank -f",
       {"t_ej_import_3", "aunque diga que está en uso en otra máquina"}},
     }},
    {"allow",
     {
      {"allow --user ana snapshot,mount",
       {"t_ej_allow_1", "permisos a un usuario"}},
      {"allow --group equipo send,receive",
       {"t_ej_allow_2", "a un grupo"}},
      {"allow --everyone snapshot",
       {"t_ej_allow_3", "a todos"}},
      {"allow --set @basicos snapshot,mount",
       {"t_ej_allow_4", "a un conjunto con nombre"}},
      {"allow --user ana clone --local",
       {"t_ej_allow_5", "solo en este dataset"}},
      {"allow --user ana clone --descend",
       {"t_ej_allow_6", "solo en los descendientes"}},
      {"allow --user ana clone --create",
       {"t_ej_allow_7", "solo en los que se creen a partir de ahora"}},
     }},
    {"unallow",
     {
      {"unallow --user ana",
       {"t_ej_unallow_1", "le quita TODOS sus permisos"}},
      {"unallow --user ana snapshot",
       {"t_ej_unallow_2", "solo ese"}},
      {"unallow --user ana -r",
       {"t_ej_unallow_3", "también en los descendientes"}},
      {"unallow --group equipo send",
       {"t_ej_unallow_4", "a un grupo"}},
      {"unallow --everyone snapshot",
       {"t_ej_unallow_5", "lo que se dio a todos"}},
      {"unallow --set @basicos mount",
       {"t_ej_unallow_6", "saca un permiso del conjunto"}},
      {"unallow --user ana clone --local",
       {"t_ej_unallow_7", "lo que tenía solo en este dataset"}},
      {"unallow --user ana clone --descend",
       {"t_ej_unallow_8", "lo que tenía solo en los descendientes"}},
      {"unallow --create destroy",
       {"t_ej_unallow_9", "lo que se concedía al crear"}},
     }},
    {"rsync",
     {
      {"rsync zfsm://casa/tank/copia",
       {"t_ej_rsync_1", "sincroniza el árbol montado"}},
      {"rsync zfsm://nas/tank/copia",
       {"t_ej_rsync_2", "entre máquinas, de agente a agente"}},
      {"rsync zfsm://casa/tank/copia --check",
       {"t_ej_rsync_3", "enseña qué haría, sin tocar nada"}},
      {"rsync zfsm://casa/tank/copia --delete",
       {"t_ej_rsync_4", "el destino acaba idéntico, y eso INCLUYE borrar"}},
      {"rsync zfsm://casa/tank/copia --wait",
       {"t_ej_rsync_5", "espera aquí en vez de devolver el trabajo"}},
      {"rsync zfsm://casa/tank/copia --on zfsm://casa/tank/datos+content/fotos",
       {"t_ej_rsync_6", "solo ese subárbol del origen"}},
      {"rsync zfsm://nas+path/srv/espejo --on zfsm://casa+path/var/www",
       {"t_ej_rsync_7", "entre rutas sueltas de dos máquinas, fuera de ZFS"}},
      {"rsync zfsm://casa/tank/copia --on zfsm://casa/tank/datos+content/{fotos,docs}",
       {"t_ej_rsync_8", "dos subárboles al mismo destino"}},
     }},
    {"cp",
     {
      {"cp /home/yo/fotos zfsm://server+path/respaldo",
       {"t_ej_cp_1", "una ruta de aquí a una ruta de otra máquina"}},
      {"cp zfsm://server/p/ds+content/fotos zfsm://laptop/t/copia",
       {"t_ej_cp_2", "un subárbol de un dataset a otro dataset"}},
      {"cp /etc/hosts zfsm://server+path/tmp --as hosts.server",
       {"t_ej_cp_3", "un fichero suelto, aterrizando con otro nombre"}},
      {"cp /home/yo/fotos /var/tmp/copia --check",
       {"t_ej_cp_4", "enseña qué haría, sin tocar nada"}},
      {"cp /home/yo/fotos zfsm://server+path/respaldo --wait",
       {"t_ej_cp_5", "espera aquí en vez de devolver el trabajo"}},
     }},
    {"breakdown",
     {
      {"breakdown fotos fotos",
       {"t_ej_breakdown_1", "el directorio «fotos» pasa a ser un dataset"}},
      {"breakdown fotos fotos videos videos",
       {"t_ej_breakdown_2", "varios pares de una vez"}},
      {"breakdown a/b/c a:b:c",
       {"t_ej_breakdown_3", "el de tres niveles, sin convertir «a» ni «b»"}},
      {"breakdown fotos fotos --wait",
       {"t_ej_breakdown_4", "espera aquí en vez de devolver el trabajo"}},
      {"breakdown --list",
       {"t_ej_breakdown_list", "qué directorios podrían pasar a ser datasets"}},
      {"breakdown --list --depth 2",
       {"t_ej_breakdown_list2", "también los de dentro, un nivel más"}},
      {"breakdown --list -r",
       {"t_ej_breakdown_list4", "todos los niveles"}},
     }},
    {"assemble",
     {
      {"assemble fotos",
       {"t_ej_assemble_1", "el dataset hijo vuelve a ser un directorio"}},
      {"assemble fotos videos",
       {"t_ej_assemble_2", "varios de una vez"}},
      {"assemble fotos --wait",
       {"t_ej_assemble_3", "espera aquí en vez de devolver el trabajo"}},
     }},
    {"todir",
     {
      {"todir /mnt/salida",
       {"t_ej_todir_1", "vuelca el contenido del dataset a un directorio"}},
      {"todir /mnt/salida --delete-source",
       {"t_ej_todir_2", "y destruye el dataset al terminar"}},
      {"todir /mnt/salida --wait",
       {"t_ej_todir_3", "espera aquí en vez de devolver el trabajo"}},
     }},
    {"fromdir",
     {
      {"fromdir /mnt/entrada",
       {"t_ej_fromdir_1", "mete ese directorio en el dataset"}},
      {"fromdir /mnt/entrada --from zfsm://nas",
       {"t_ej_fromdir_2", "el directorio sale de otra máquina"}},
      {"fromdir /mnt/entrada --subdir importado/2024",
       {"t_ej_fromdir_3", "dónde dejarlo dentro del dataset"}},
      {"fromdir /srv/fotos --from zfsm://nas --delete-source",
       {"t_ej_fromdir_delete", "lo mueve: copia, verifica y borra el original"}},
     }},
    {"send",
     {
      {"send zfsm://casa/tank/copia",
       {"t_ej_send_1", "manda el snapshot actual a otro dataset"}},
      {"send zfsm://casa/tank/copia --level",
       {"t_ej_send_level", "solo lo nuevo desde el último snapshot en común"}},
      {"send zfsm://nas/tank/copia",
       {"t_ej_send_2", "a otra máquina"}},
      {"send zfsm://casa/tank/copia --from @ayer",
       {"t_ej_send_3", "elige cuál se manda"}},
      {"send zfsm://nas/tank/copia --base @ayer",
       {"t_ej_send_4", "solo lo que cambió desde ahí: nivelar"}},
      {"send zfsm://nas/tank/copia --base #base",
       {"t_ej_send_bookmark", "lo mismo desde un bookmark, aunque @ayer ya no exista"}},
      {"send zfsm://nas/tank/copia --level -n",
       {"t_ej_send_n", "ensayo: cuánto mandaría, sin lanzar nada"}},
      {"send zfsm://casa/tank/copia --wait",
       {"t_ej_send_5", "espera aquí en vez de devolver el trabajo"}},
      {"send zfsm://nas/tank/copia -R -w",
       {"t_ej_send_6", "replicación, y lo cifrado viaja en crudo"}},
      {"send zfsm://nas/tank/copia --resume",
       {"t_ej_send_7", "continúa una recepción que se cortó"}},
      {"send zfsm://nas/tank/copia --discard-partial",
       {"t_ej_send_8", "la descarta y vuelve a empezar"}},
      {"send zfsm://nas+path/copias/tank-ayer.zfs",
       {"t_ej_send_9", "vuelca el flujo en un fichero de otra máquina"}},
      {"send zfsm://casa/tank/restaurado --from zfsm://nas+path/copias/tank-ayer.zfs",
       {"t_ej_send_10", "lo recibe de ese fichero, como si fuera el snapshot"}},
      {"send zfsm://nas+path/copias/tank-ayer.zfs.zst --comp zstd",
       {"t_ej_send_11", "el fichero, comprimido con zstd"}},
      {"send zfsm://nas+path/copias/tank-ayer.zfs.gz --comp gzip:9",
       {"t_ej_send_12", "con gzip, al máximo"}},
     }},
    {"jobs",
     {
      {"jobs",
       {"t_ej_jobs_1", "los que corren o esperan turno"}},
      {"jobs --history",
       {"t_ej_jobs_2", "todos, incluidos los terminados"}},
      {"jobs -a",
       {"t_ej_jobs_6", "los de todas las conexiones"}},
      {"jobs -a --detail",
       {"t_ej_jobs_7", "y qué hace cada uno"}},
      {"jobs --running",
       {"t_ej_jobs_3", "solo los que corren ahora"}},
      {"jobs --queued",
       {"t_ej_jobs_4", "solo los que esperan turno"}},
      {"jobs --done --failed",
       {"t_ej_jobs_5", "los que acabaron, bien o mal"}},
      {"jobs --cancelled",
       {"t_ej_jobs_8", "los que alguien canceló"}},
     }},
    {"job",
     {
      {"job c077a9bbd923c4ab",
       {"t_ej_job_1", "el estado de un trabajo"}},
      {"job cancel c077a9bbd923c4ab",
       {"t_ej_job_2", "lo cancela; no deshace lo ya hecho"}},
     }},
    {"repair-mounts",
     {
      {"repair-mounts",
       {"t_ej_repair_mounts_1", "enseña los que se quedaron en un punto temporal"}},
      {"repair-mounts --apply",
       {"t_ej_repair_mounts_2", "los devuelve a su sitio"}},
     }},
    {"authorize-key",
     {
      {"authorize-key nas",
       {"t_ej_authorize_key_1", "desde aquí se entrará allí sin contraseña"}},
     }},
    {"export-trust",
     {
      {"export-trust nas",
       {"t_ej_export_trust_1", "lleva el almacén de confianza a esa máquina"}},
     }},
    {"accounts",
     {
      {"accounts",
       {"t_ej_accounts_1", "los usuarios de la máquina"}},
      {"accounts --groups",
       {"t_ej_accounts_2", "y sus grupos"}},
     }},
    {"peers",
     {
      {"peers",
       {"t_ej_peers_1", "qué máquinas sabe alcanzar el daemon de aquí"}},
      {"peers --push --role pull --on zfsm://backup",
       {"t_ej_peers_pull", "la máquina de copias solo podrá traer de las demás, no tocarlas"}},
      {"peers --push",
       {"t_ej_peers_2", "le entrega las credenciales de las demás"}},
      {"peers --listen 0.0.0.0",
       {"t_ej_peers_3", "para que pueda RECIBIR una nivelación"}},
      {"peers --listen 127.0.0.1",
       {"t_ej_peers_4", "vuelve a atender solo por el túnel"}},
      {"peers --check --on zfsm://backup",
       {"t_ej_peers_check", "a cuáles llega de verdad la máquina de copias"}},
     }},
    {"log",
     {
      {"log",
       {"t_ej_log_1", "las últimas 200 líneas"}},
      {"log --lines 2000",
       {"t_ej_log_2", "más historia"}},
      {"log --on zfsm://nas",
       {"t_ej_log_3", "el de otra máquina"}},
     }},
    {"install-daemon",
     {
      {"install-daemon",
       {"t_ej_install_daemon_1", "instala o actualiza el de esta máquina"}},
      {"install-daemon --on zfsm://laptop",
       {"t_ej_install_daemon_2", "el de otra"}},
      {"install-daemon -a --check",
       {"t_ej_install_daemon_3", "qué haría en cada conexión, sin tocar nada"}},
      {"install-daemon -a",
       {"t_ej_install_daemon_4", "pone al día todas las conexiones conocidas"}},
      {"install-daemon zfsm://*",
       {"t_ej_install_daemon_5", "reinstala en todas, aunque estén al día"}},
      {"install-daemon --on zfsm://server --force",
       {"t_ej_install_daemon_6", "aunque tenga trabajos en curso, que se cortan"}},
     }},
    {"install-package",
     {
      {"install-package --package /tmp/zfsmgr-2.0.0 --on zfsm://nas",
       {"t_ej_install_package_1", "instala el paquete en otra máquina, con su daemon"}},
      {"install-package --package /tmp/zfsmgr-2.0.0 --on zfsm://laptop --no-daemon",
       {"t_ej_install_package_2", "solo el CLI y la interfaz"}},
      {"install-package --package /tmp/zfsmgr-2.0.0 --on zfsm://server --cli-only --force",
       {"t_ej_install_package_3", "un servidor: sin interfaz, y el daemon aunque tenga trabajos"}},
     }},
    {"format",
     {
      {"format",
       {"t_ej_format_1", "dice cuál está puesto"}},
      {"format text",
       {"t_ej_format_2", "columnas alineadas, para leer"}},
      {"format tsv",
       {"t_ej_format_3", "tabuladores, para guiones"}},
      {"format json",
       {"t_ej_format_4", "con tipos: los números son números"}},
     }},
    {"cls",
     {
      {"cls",
       {"t_ej_cls_1", "limpia la pantalla; «clear» es la del pool"}},
     }},
    {"sessions",
     {
      {"sessions",
       {"t_ej_sessions_1", "quién más tiene ZFSMgr abierto, y a qué máquinas llega"}},
      {"sessions close unib",
       {"t_ej_sessions_2", "le pide a la sesión abierta en unib que se cierre"}},
      {"sessions close unib --force",
       {"t_ej_sessions_3", "la cierra el daemon de unib: para una colgada"}},
     }},
    {"master-key",
     {
      {"master-key",
       {"t_ej_master_key_1", "las llaves que abren ZFSMgr además de la contraseña"}},
      {"master-key add --label \"llave azul\"",
       {"t_ej_master_key_2", "registra la llave conectada: hay que tocarla dos veces"}},
      {"master-key remove 1",
       {"t_ej_master_key_3", "la quita: deja de abrir; en la llave no se borra nada"}},
     }},
    {"master-password",
     {
      {"master-password",
       {"t_ej_master_password_1", "pide la vieja y la nueva, sin eco"}},
      {"master-password --old-fd 3 --new-fd 4",
       {"t_ej_master_password_2", "las dos por descriptor"}},
     }},
    {"yes",
     {
      {"yes",
       {"t_ej_yes_1", "dice si está puesto"}},
      {"yes on",
       {"t_ej_yes_2", "deja de preguntar antes de lo destructivo"}},
      {"yes off",
       {"t_ej_yes_3", "vuelve a preguntar"}},
     }},
    {"help",
     {
      {"help",
       {"t_ej_help_1", "todas las órdenes"}},
      {"help rsync",
       {"t_ej_help_2", "el detalle de una"}},
      {"help rs",
       {"t_ej_help_3", "vale la abreviatura"}},
     }},
    {"exit",
     {
      {"exit",
       {"t_ej_exit_1", "cierra la sesión; también «quit» y Ctrl-D"}},
     }},
};

const std::vector<Orden> kOrdenes = {
    // --- Navegación
    {"cd", {"t_navegaci_n_60cb06", "Navegación"}, {"t_destino_132a32", "[destino]"}, {"t_cambia_de__33cb85", "Cambia de sitio. Sin argumento, a la raíz."},
     {{{"t_destino_bb3347", "<destino>"},
       {"t_ruta_relat_fb879d", "Ruta relativa, absoluta (/WinBox/winpool), URL completa, «..», «.» o «-» (el sitio "
       "anterior)."}}},
     {{"t_la_posici__ad7fe5", "La posición es una URL, y todas las órdenes actúan sobre ella. Eso hace que "
      "cualquier orden se pueda copiar del historial, ponerle --on <url> y ejecutarla "
      "suelta."},
      {"t_dos_reglas_8d26b6", "Dos reglas quitan ambigüedad a una ruta relativa: si el primer tramo nombra una "
      "CONEXIÓN, la ruta es absoluta; y si es el POOL en el que ya estás, es el nombre ZFS "
      "completo."},
      {"t_se_comprue_d745a0", "Se comprueba que el destino EXISTA, como el cd de cualquier intérprete."},
      {"t_cd_ficheros", "Dentro de `+content/…` o de `+path/…` lo relativo son directorios, como en una "
      "shell: `cd sub` baja y `cd ..` sube uno; desde la raíz de la sección, `cd ..` vuelve al "
      "dataset o a la máquina. Tiene que ser un directorio que exista."}},
     Objetivo::Cualquiera,
     {}},
    {"pwd", {"t_navegaci_n_60cb06", "Navegación"}, {"", ""}, {"t_la_url_act_1bd7d8", "La URL actual."}, {}, {}},
    {"ls", {"t_navegaci_n_60cb06", "Navegación"}, {"t_destino_132a32", "[destino]"},
     {"t_lista_lo_q_661d7f", "Lista lo que hay. En la raíz las conexiones, en una conexión los pools, en un dataset "
     "sus hijos, snapshots y bookmarks."},
     {{{"t_content_ru_7a5f3d", "+content[/ruta]"}, {"t_los_ficher_2b8359", "Los ficheros de dentro."}},
      {{"t_path_ruta", "+path[/ruta]"},
       {"t_path_ruta_q", "En una máquina: cualquier ruta suya, dentro o fuera de ZFS."}},
      {{"t_properties_5ce56d", "+properties[/prop]"}, {"t_las_propie_137429", "Las propiedades."}},
      {{"t_permission_226be2", "+permissions"}, {"t_los_permis_7d7f8b", "Los permisos delegados."}},
      {{"t_ls_pool", "--pool"}, {"t_ls_pool_q", "Con +properties en un pool: las propiedades del POOL (las de `zpool get`), no las de su dataset raíz."}},
      {{"t_r_90cdb7", "-r"}, {"t_ls_r_q", "En un dataset: TODO lo que cuelga de él, él incluido, con el nombre completo; en json también el guid, la creación y el cifrado."}}},
     {{"t_ls_ram_ddt", "RAM DDT es la memoria que ZFS dedica AHORA MISMO a la tabla de "
      "deduplicación de ese pool, y se lee junto a DEDUP: un pool con DEDUP «1.00» y una RAM "
      "DDT de cientos de megas está pagando memoria sin ahorrar disco. En blanco quiere decir "
      "que ese pool no tiene tabla, que no es lo mismo que tenerla vacía."},
      {"t_ls_dedup", "DEDUP solo sale al listar POOLS, porque la deduplicación es del pool entero: "
      "ZFS no reparte el ahorro entre sus datasets. «1.00» quiere decir que ahí no hay nada "
      "deduplicado, tanto si `dedup` está apagado como si está puesto y no ha ahorrado nada."},
      {"t_ls_estado", "La columna ESTADO contesta lo mismo para las dos clases de cosa: «mounted» o "
      "«unmounted» para un dataset, y para un volumen si su dispositivo está expuesto —«device» o "
      "«no-device»—. Un «?» es que el agente de esa máquina es anterior a esto y no sabe decirlo."},
      {"t_ls_bookmarks", "Los bookmarks salen detrás de los snapshots, de tipo «bookmark» y sin "
      "tamaño: no guardan datos, solo marcan un snapshot. «ls tank/datos#marca» da su detalle, "
      "como «info»."},
      {"t_en_windows_42a2d3", "En Windows el contenido no está donde dice el «mountpoint»: el pool se monta en una "
      "letra de unidad y los descendientes heredan la del POOL. Se traduce solo."}},
     Objetivo::Cualquiera,
     {}},
    {"info", {"t_navegaci_n_60cb06", "Navegación"}, {"t_destino_132a32", "[destino]"}, {"t_info_res4", "El detalle de lo que se nombre: una conexión (con su daemon), un pool —también uno sin importar, con sus dispositivos—, un dataset, un snapshot, un bookmark o un fichero (`+content`, `+path`) y el dataset al que pertenece."}, {}, {},
     Objetivo::Cualquiera, {}},

    // --- Conexiones
    {"create", {"t_grupo_crear", "Crear y destruir, en cualquier nivel"}, {"t_create_uso3", "<nombre>|@<nombre>|#<nombre> …"},
     {"t_create_res3", "Crea un nodo DONDE ESTÁS: en la raíz una conexión, en una conexión un pool, en un "
     "dataset un hijo, con « @ » delante un snapshot y con « # » un bookmark."},
     {{{"t_name_type__f51f24", "--name <n> / --type <LOCAL|SSH> / --os <s>"}, {"t_conexi_n_n_42c7eb", "Conexión: nombre visible, LOCAL o SSH, sistema."}},
      {{"t_host_port__2ddcc9", "--host <h> / --port <n> / --user <u> / --key <ruta>"}, {"t_conexi_n_c_c0e9ec", "Conexión: cómo se llega a la máquina."}},
      {{"t_sudo_d34723", "--sudo"}, {"t_conexi_n_l_0e9498", "Conexión: la máquina necesita elevar."}},
      {{"t_family_forma", "--family <auto|ipv4|ipv6>"}, {"t_family_q", "Conexión: qué direcciones prueba ssh."}},
      {{"t_password_f_33329f", "--password-fd <n>"}, {"t_create_pfd_q", "Conexión: la contraseña, por descriptor. Dataset cifrado con frase: la frase."}},
      {{"t_dispositiv_538150", "<dispositivo>..."}, {"t_pool_en_cu_472c48", "Pool: en cuáles se crea. SE ESCRIBEN."}},
      {{"t_o_p_v_o_p__3f8555", "-o p=v / -O p=v / --mountpoint <ruta>"}, {"t_pool_propi_383914", "Pool: propiedades y punto de montaje."}},
      {{"t_f_0abbcb", "-f"}, {"t_pool_fuerz_68fe4a", "Pool: fuerza aunque parezcan en uso."}},
      {{"t_create_opts_as", "--opts-as <zfsm://conexión/pool>"}, {"t_create_opts_as_q", "Pool: con las mismas opciones que ese otro pool."}},
      {{"t_prop_valor_4ef240", "prop=valor"}, {"t_dataset_pr_545aca", "Dataset: propiedades del hijo."}},
      {{"t_create_arroba", "@<nombre>"}, {"t_create_arroba_q", "Snapshot del dataset donde está."}},
      {{"t_create_almohadilla", "#<nombre>"}, {"t_create_almohadilla_q2", "Bookmark del snapshot donde está, o del que se nombre con --on (también de otro bookmark): guarda su sitio, no sus datos, y sirve de base para «send --base #<nombre>»."}},
      {{"t_r_90cdb7", "-r"}, {"t_tambi_n_de_5714fd", "Snapshot: también de los descendientes."}}},
     {{"t_la_contras_46d37f", "La contraseña NUNCA se pasa por argumento: iría en argv y se vería en `ps` para "
      "cualquier usuario de la máquina. O se teclea, o entra por un descriptor."},
      {"t_se_guarda__a5a7bd", "Se guarda cifrada con la contraseña maestra. Sin ella no se guarda en claro."},
      {"t_crear_un_p_9b7a8c", "Crear un POOL es la orden más destructiva de todas: escribe en los dispositivos que "
      "se le den y lo que hubiera en ellos se pierde. La confirmación los enumera uno a "
      "uno."},
      {"t_create_opts_as_det", "«--opts-as» copia lo que se ELIGIÓ para ese pool —sus propiedades con "
      "origen local: ashift, autotrim, compatibility…, y las de su dataset raíz: compression, "
      "atime…—. No copia las de la importación (altroot, cachefile, readonly), el cifrado, el "
      "punto de montaje —montaría el pool nuevo encima del viejo—, las propiedades de usuario "
      "—entre ellas la programación de snapshots—, las que no existen en la máquina de destino "
      "ni las que valen lo mismo que tendrían por defecto. "
      "En el intérprete no crea nada todavía: escribe en el indicador la orden con esas opciones "
      "puestas, para leerla, cambiarla si hace falta y pulsar Intro. Lo que ya lleve la línea "
      "(«-o ashift=9») gana a lo copiado."},
      {"t_create_arroba_det", "Un nombre con « @ » delante crea un snapshot y no un hijo: `create @ayer` "
      "sobre `tank/datos` deja `tank/datos@ayer`. Es el mismo marcador que distingue un "
      "snapshot en la URL, así que no hay una regla nueva que recordar."},
      {"t_create_bookmark_det", "Con « # » delante, un bookmark del mismo dataset: `create #base` estando "
      "en `tank/datos@ayer` deja `tank/datos#base`. Desde un dataset no hay nada que marcar: hace "
      "falta estar en el snapshot o nombrarlo con --on. El nombre admite letras, dígitos, «-_.:» y "
      "espacio, y no vale ninguna bandera."},
      {"t_create_frase_det", "Un dataset con encryption (on o aes-…) y keyformat=passphrase (y keylocation=prompt, o sin ella) pide "
      "la frase dos veces sin eco, o la lee de --password-fd. Nunca va por argumento: el daemon se "
      "la da a `zfs create` por una tubería."}},
     // `create` vale en TODOS los niveles —raíz, conexión, dataset— y decide por dónde se
     // está. Declarando `Dataset`, el preámbulo exigía estar en uno y crear un pool desde
     // el intérprete era imposible: `create <pool> <disco>` en una conexión moría con
     // «hace falta un dataset» antes de llegar a la orden.
     Objetivo::Cualquiera,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::UnaOMas}},
     // De `zpool create [-fnd] [-R root] [-t nombre]` y de
     // `zfs create [-Pnpuv] [-b bloque] [-V tamaño]`, menos las que la orden ya declara
     // arriba —`-f`, `-o`, `-O`, `--mountpoint`, `-r`—. Es la UNIÓN de los dos mandatos
     // porque `create` es uno solo: cuál se usa lo decide dónde se está, y si una bandera
     // no vale en ese nivel lo dice el propio zfs/zpool, que es quien lo sabe.
     {{"-n", false, {"t_nat_create_n", "Ensayo: enseña lo que haría y no lo hace."}}, {"-d", false, {"t_nat_create_d", "Pool: sin activar ninguna característica."}}, {"-R", true, {"t_nat_create_Rmay", "Pool: raíz alternativa donde montarlo."}}, {"-t", true, {"t_nat_create_t", "Pool: nombre temporal, solo hasta el próximo arranque."}},
      {"-p", false, {"t_nat_create_p", "Dataset: crea también los padres que falten."}}, {"-u", false, {"t_nat_create_u", "Dataset: no lo monta al crearlo."}}, {"-v", false, {"t_nat_create_v", "Dataset: cuenta lo que va haciendo."}}, {"-P", false, {"t_nat_create_Pmay", "Dataset: ensayo, en formato analizable."}},
      {"-s", false, {"t_nat_create_s", "Volumen: sin reservar el espacio por adelantado."}}, {"-b", true, {"t_nat_create_b", "Volumen: tamaño de bloque."}}, {"-V", true, {"t_nat_create_Vmay", "Crea un VOLUMEN de ese tamaño, no un sistema de ficheros."}}}},
    {"destroy", {"t_grupo_crear", "Crear y destruir, en cualquier nivel"}, {"t_destino_r__8b306f", "[destino] [-r|-R] [-f]"},
     {"t_destruye_l_77f9b5", "Destruye lo que hay DONDE ESTÁS. Antes dice qué se pierde y qué se conserva; para un pool o un dataset hay que escribir su nombre."},
     {{{"t_r_90cdb7", "-r"}, {"t_con_sus_de_7eb43b", "Con sus descendientes."}},
      {{"t_r_24fd93", "-R"}, {"t_con_sus_de_b90f87", "Con sus descendientes y lo que dependa de ellos."}},
      {{"t_f_0abbcb", "-f"}, {"t_fuerza_aun_e2d851", "Fuerza aunque esté en uso."}}},
     {{"t_destroy_que_borra", "En una CONEXIÓN la quita de la configuración y no toca nada en la máquina. En un "
      "POOL es `zpool destroy` — `zfs destroy` sobre el dataset raíz de un pool no "
      "funciona—. En un dataset, snapshot o bookmark, `zfs destroy` (un bookmark sin banderas). En `+content/<ruta>` borra ESE "
      "fichero, o con -r ese directorio; nunca la raíz del dataset, nada bajo .zfs ni de un "
      "snapshot, y no entra en un dataset hijo montado dentro."},
      {"t_destroy_ensayo_det", "«-n» es un ensayo, también con -y: no pregunta ni borra nada, y enseña "
      "con `zfs destroy -nv` lo que se llevaría. Solo con un dataset o un snapshot; sobre un pool, "
      "una conexión, un fichero o un bookmark se rechaza sin tocar nada. Las demás banderas del "
      "mandato original (-v, -p, -d) llegan tal cual a `zfs destroy`."}},
     // Lo mismo que `create`: en una conexión la quita, en la raíz de un pool destruye el
     // pool, y en un dataset o una instantánea es `zfs destroy` —lo que dice el párrafo de
     // aquí arriba—. Pidiendo un dataset no se llegaba nunca a las dos primeras.
     Objetivo::Cualquiera,
     {},
     {{"-f", false, {"t_nat_destroy_f", "Fuerza el desmontaje de lo que esté en uso."}}, {"-n", false, {"t_nat_destroy_n", "Ensayo: no borra nada, dice qué borraría."}}, {"-p", false, {"t_nat_destroy_p", "Con las estadísticas en formato analizable."}}, {"-R", false, {"t_nat_destroy_Rmay", "También los clones que dependan de ello."}}, {"-r", false, {"t_nat_destroy_r", "También sus descendientes."}}, {"-v", false, {"t_nat_destroy_v", "Cuenta lo que va borrando."}}, {"-d", false, {"t_nat_destroy_d", "Lo marca para borrarlo cuando se quite el último hold."}}}},
    {"devices", {"t_conexiones_3785cd", "Conexiones"}, {"t_devices_uso", "[--free]"},
     {"t_devices_res", "Los discos de la máquina, para elegir dónde crear un pool."},
     {{{"t_devices_free", "--free"}, {"t_devices_free_q", "Solo los que no están en uso."}}},
     {{"t_devices_det", "Salen todos, con la columna OCUPADO, y no solo los libres: esconder los "
      "ocupados escondería justo el disco que uno va a reutilizar a propósito —el de un "
      "pool viejo, por ejemplo—."},
      {"t_devices_det2", "OCUPADO es una comodidad, no un veredicto: dice que el dispositivo o "
      "alguno de sus hijos tiene sistema de ficheros o está montado. Quien vaya a escribir "
      "en él decide."},
      {"t_devices_det3", "ID es el nombre estable del dispositivo, el que no cambia entre arranques "
       "y conviene usar al crear un pool (en Linux, el de /dev/disk/by-id/ con modelo y número de "
       "serie). Todos sus alias salen con «format json» o «format tsv»."}},
     Objetivo::Conexion,
     {}},
    {"labelclear", {"t_pools_2fd96d", "Pools"}, {"t_labelclear_uso", "<dispositivo> [-f]"},
     {"t_labelclear_res", "Borra la etiqueta de ZFS de un dispositivo que ya no es de ningún pool."},
     {{{"t_labelclear_f", "-f"}, {"t_labelclear_f_q", "Aunque zpool crea que podría estar en uso (un pool exportado)."}}},
     {{"t_labelclear_det", "Para lo que se queda atrás: la etiqueta de un pool viejo en un disco "
       "reutilizado, que sigue saliendo entre los importables. «status <pool>» o «info "
       "zfsm://maquina/<pool>» de ese pool dicen en qué dispositivo está."},
      {"t_labelclear_det2", "NUNCA sobre algo en uso: si el dispositivo, o una partición suya, "
       "pertenece a un pool importado, se niega aunque se pida -f. Borrar esa etiqueta "
       "sería perder el pool."}},
     Objetivo::Conexion,
     {{"dispositivo", Ranura::Tipo::Ruta, Ranura::Cuantas::Una}}},
    {"edit", {"t_conexiones_3785cd", "Conexiones"}, {"t_name_host_73f07e", "[--name <n>] [--host <h>] …"},
     {"t_cambia_una_58f563", "Cambia una conexión. Pulsar Intro conserva el valor actual."},
     // Cada opción con su «<...>»: es lo que le dice al léxico que se lleva por delante el
     // componente siguiente. Sin eso, `edit prueba --name Renombrada` no era «cambia el
     // nombre»: «--name» quedaba como bandera suelta y «Renombrada» como una segunda
     // palabra que la orden no admite, así que respondía con la línea de uso. La orden
     // entera era inservible fuera del modo interactivo.
     {{{"t_edit_name", "--name <n> / --type <LOCAL|SSH> / --os <s>"},
       {"t_edit_name_q", "Nombre visible, tipo y sistema."}},
      {{"t_edit_host", "--host <h> / --port <n> / --user <u> / --key <ruta>"},
       {"t_edit_host_q", "Cómo se llega a la máquina."}},
      {{"t_edit_sudo", "--sudo / --no-sudo"}, {"t_edit_sudo_q", "Si la máquina necesita elevar."}},
      {{"t_family_forma", "--family <auto|ipv4|ipv6>"}, {"t_family_edit_q", "Qué direcciones prueba ssh."}},
      {{"t_edit_no_key", "--no-key"}, {"t_edit_no_key_q", "Quita la clave SSH: se entra con contraseña."}},
      {{"t_password_76e3cd", "--password"}, {"t_pide_una_c_dbc5c6", "Ya no hace falta: la contraseña se pregunta siempre, e Intro conserva la guardada."}},
      {{"t_edit_pfd", "--password-fd <n>"}, {"t_edit_pfd_q", "La contraseña, por descriptor."}},
      {{"t_edit_addresses", "--addresses <a,b,…>"},
       {"t_edit_addresses_q", "Todas las direcciones de la máquina, en orden: cada ordenador usa la primera que le responde."}},
      {{"t_edit_keep_pw", "--keep-password"},
       {"t_edit_keep_pw_q", "No pregunta la contraseña: conserva la guardada."}}},
     {{"t_edit_det_local2", "Sobre la conexión de tipo LOCAL —la de este ordenador, que se llama como "
       "él—, esto es lo que cambia las credenciales de sudo de esta máquina: «edit <este-ordenador> "
       "--user <u> --password». Se comprueban al vuelo —si no "
       "elevan, se dice— y se refresca lo que la sesión tenía recordado, incluido el "
       "material TLS que se leyó elevando con la contraseña anterior. Sin eso, el cambio "
       "parecía no surtir efecto hasta salir y volver a entrar."}},
     Objetivo::Conexion,
     {}},
    {"connect", {"t_conexiones_3785cd", "Conexiones"}, {"t_destino_132a32", "[destino]"}, {"t_marca_la_c_c52a74", "Marca la conexión como usable."}, {}, {},
     Objetivo::Conexion,
     {}},
    {"probe", {"t_conexiones_3785cd", "Conexiones"}, {"t_destino_132a32", "[destino]"},
     {"t_pr_res", "Comprueba una conexión: si responde, qué sistema hay, si sudo acepta la "
      "contraseña, qué OpenZFS y qué daemon."},
     {},
     {{"t_pr_det1", "Avisa si el sistema no es el que dice la conexión, si sudo no acepta la "
       "contraseña guardada, si falta OpenZFS o es antiguo, y si no se llega al daemon o está "
       "anticuado. Funciona también con una conexión desconectada: es como se decide "
       "conectarla."},
      {"t_pr_det4", "En JSON cada estado es un código fijo: sudo (ok, wrong_password, smartcard_pin, "
       "needs_password, missing, could_not_check, not_used), openzfs (ok, too_old, not_loaded, missing, "
       "unknown), daemon (ok, outdated, latest, ahead, unknown, unreachable)."}},
     Objetivo::Cualquiera, {}},
    {"disconnect", {"t_conexiones_3785cd", "Conexiones"}, {"t_destino_132a32", "[destino]"},
     {"t_la_aparta__62eeb8", "La aparta: el intérprete deja de hablar con ella y se cierra su túnel."},
     {},
     {{"t_es_la_mism_796aa1", "Es la MISMA marca que usa la interfaz gráfica. Navegar hasta una conexión apartada sí "
      "se permite, porque hay que poder llegar para volver a conectarla."}},
     Objetivo::Conexion,
     {}},
    {"refresh", {"t_conexiones_3785cd", "Conexiones"}, {"t_destino_132a32", "[destino]"},
     {"t_suelta_t_n_bedff9", "Suelta túnel, material TLS y castigos, relee la configuración y vuelve a sondear."},
     {},
     {{"t_no_es_un_l_2b8c41", "No es un listado: es lo que hay que hacer cuando algo se ha quedado colgado."}},
     Objetivo::Conexion,
     {}},

    // --- Dataset
    {"rename", {"t_dataset_105268", "Datasets"}, {"t_nuevo_dcceab", "<nuevo>"}, {"t_renombra_e_e71b10", "Renombra el dataset."}, {},
     {{"t_rename_barra", "Sin barra, el nombre nuevo cuelga del MISMO padre: «rename archivo» sobre "
      "`tank/datos` deja `tank/archivo`."},
      {"t_rename_barra2", "Con barra se cambia de padre, y entonces hay que nombrar los dos: «rename "
      "zfsm://casa/tank/datos tank/archivo». Suelto no vale —un nombre con barra se lee igual que "
      "una ruta, y no habría forma de saber cuál de los dos es—."}},
     Objetivo::DatasetOInstantanea,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::Una}},
     {{"-f", false, {"t_nat_rename_f", "Fuerza el desmontaje del destino si hace falta."}}, {"-p", false, {"t_nat_rename_p", "Crea los padres que falten en el nombre nuevo."}}, {"-u", false, {"t_nat_rename_u", "No vuelve a montarlo después."}}, {"-r", false, {"t_nat_rename_r", "Renombra el snapshot en todos los descendientes."}}}},
    {"mount", {"t_dataset_105268", "Datasets"}, {"t_f_9bd72b", "[-f]"}, {"t_lo_monta_6d9042", "Lo monta."}, {}, {},
     Objetivo::Dataset,
     {},
     {{"-f", false, {"t_nat_mount_f", "Fuerza el montaje."}}, {"-l", false, {"t_nat_mount_l", "Carga antes la clave de cifrado si hace falta."}}, {"-v", false, {"t_nat_mount_v", "Cuenta lo que va haciendo."}}, {"-O", false, {"t_nat_mount_Omay", "Monta encima aunque el punto de montaje no esté vacío."}}, {"-o", true, {"t_nat_mount_o", "Opciones de montaje, solo para esta vez."}}, {"-a", false, {"t_nat_mount_a", "Todos los datasets que deban montarse."}}}},
    {"unmount", {"t_dataset_105268", "Datasets"}, {"t_f_9bd72b", "[-f]"}, {"t_lo_desmont_a9975c", "Lo desmonta."}, {}, {},
     Objetivo::Dataset,
     {},
     {{"-f", false, {"t_nat_unmount_f", "Fuerza aunque haya ficheros abiertos."}}, {"-u", false, {"t_nat_unmount_u", "Descarga además la clave de cifrado."}}, {"-a", false, {"t_nat_unmount_a", "Todos los que estén montados."}}}},
    {"promote", {"t_dataset_105268", "Datasets"}, {"", ""}, {"t_promueve_u_eb988f", "Promueve un clon a dataset independiente."}, {}, {},
     Objetivo::Dataset,
     {}},
    {"get", {"t_dataset_105268", "Datasets"}, {"t_propiedad_77632b", "[propiedad]"}, {"t_lee_las_pr_521610", "Lee las propiedades. Sin nombre, todas."}, {},
     {{"t_tab_props", "El tabulador completa el nombre PREGUNTÁNDOSELO a la máquina, así que ofrece "
      "las que ese dataset tiene de verdad y no una lista escrita aquí que envejecería con "
      "cada versión de OpenZFS."}},
     Objetivo::DatasetOInstantanea,
     {{"propiedad", Ranura::Tipo::Texto, Ranura::Cuantas::Opcional}}},
    {"set", {"t_dataset_105268", "Datasets"}, {"t_prop_valor_b7871d", "<prop>=<valor> [más...]"}, {"t_escribe_pr_b449c1", "Escribe propiedades."}, {},
     {{"t_tab_valores", "El tabulador completa el nombre y, tras el « = », los valores posibles de "
      "las que tienen lista cerrada —`compression`, `canmount`, `sync`…—. Para `quota` o "
      "`mountpoint` no ofrece nada, que es mejor que inventar."}},
     Objetivo::DatasetOInstantanea,
     {{"props", Ranura::Tipo::Property, Ranura::Cuantas::UnaOMas}}},
    {"inherit", {"t_dataset_105268", "Datasets"}, {"t_inherit_uso", "<prop> [más...] [-r]"},
     {"t_inherit_desc", "Devuelve propiedades a su valor heredado (o al de por omisión)."},
     {{{"t_r_90cdb7", "-r"}, {"t_con_sus_de_7eb43b", "Con sus descendientes."}}},
     {},
     Objetivo::DatasetOInstantanea,
     {{"props", Ranura::Tipo::Texto, Ranura::Cuantas::UnaOMas}}},
    {"load-key", {"t_dataset_105268", "Datasets"}, {"t_lk_uso", "[--password-fd <n>]"},
     {"t_carga_la_c_0013a3", "Carga la clave de cifrado. La frase se teclea."},
     {{{"t_edit_pfd", "--password-fd <n>"}, {"t_lk_fd_q", "La frase, por descriptor. Sin ella se "
       "teclea."}}},
     {{"t_lk_det1", "En un dataset que hereda el cifrado, la clave es la de su RAÍZ de cifrado "
       "(`encryptionroot`), y es esa la que se carga: se dice antes de pedir la frase."},
      {"t_lk_det2", "No pide nada si el dataset no está cifrado o si la clave ya está cargada. Si "
       "`keylocation` apunta a un fichero, la clave se lee de ahí."},
      {"t_lk_det3", "La frase NUNCA viaja por argumento: va cifrada dentro de la petición al daemon, "
       "que se la da a `zfs load-key` por la entrada estándar."}},
     Objetivo::Dataset, {}},
    {"unload-key", {"t_dataset_105268", "Datasets"}, {"", ""}, {"t_descarga_l_d86fbd", "Descarga la clave de cifrado."}, {}, {},
     Objetivo::Dataset, {}},
    {"schedule", {"t_grupo_snapshots", "Snapshots"},
     {"t_sch_uso4", "[--daily <n>] [--recursive] [--to <zfsm://con/pool/ds>] [--level] [--origin <zfsm://con/pool/ds>] [--off|--clear] | --pullers | --release-puller <etiqueta> | run [--wait] | status [-a | <conexión>]"},
     {"t_sch_res", "La programación de snapshots del dataset. Sin opciones, la enseña."},
     {{{"t_sch_ret", "--hourly <n> / --daily <n> / --weekly <n> / --monthly <n> / --yearly <n>"},
       {"t_sch_ret_q", "Cuántas guardar de cada clase. 0 es «ninguna de esas»."}},
      {{"t_sch_rec", "--recursive / --no-recursive"},
       {"t_sch_rec_q", "Si cubre también a los descendientes."}},
      {{"t_sch_to2", "--to <zfsm://conexión/pool/dataset>"},
       {"t_sch_to_q3", "A dónde se nivela lo programado: la URL de un dataset."}},
      {{"t_sch_no_to", "--no-to"}, {"t_sch_no_to_q", "Quita el destino. Exige --no-level si nivelaba."}},
      {{"t_sch_origin", "--origin <zfsm://conexión/pool/dataset>"},
       {"t_sch_origin_q", "Este dataset guarda una copia de ese otro, que el daemon de ESTA máquina trae."}},
      {{"t_sch_no_origin", "--no-origin"}, {"t_sch_no_origin_q", "Deja de traer: quita el origen."}},
      {{"t_sch_pullers", "--pullers"}, {"t_sch_pullers_q", "En el origen: qué máquinas traen una copia de este dataset."}},
      {{"t_sch_release_puller", "--release-puller <etiqueta>"},
       {"t_sch_release_puller_q2", "En el origen: borra el bookmark que guarda la base de esa copia (de una máquina que ya no va a volver)."}},
      {{"t_sch_level", "--level / --no-level"},
       {"t_sch_level_q", "Nivelar contra el destino después de cada snapshot. Exige --to."}},
      {{"t_sch_off", "--off"}, {"t_sch_off_q", "La apaga CONSERVANDO lo configurado."}},
      {{"t_sch_clear", "--clear"}, {"t_sch_clear_q", "Borra la programación: como si nunca la hubiera tenido."}},
      {{"t_sch_status_a", "-a"}, {"t_sch_status_a_q", "Con «status»: el estado en todas las conexiones."}},
      {{"t_sch_wait", "--wait"}, {"t_sch_wait_q", "Con «run»: esperar a que acabe la nivelación, enseñando el avance."}}},
     {{"t_sch_det1", "Fijar cualquier valor la ACTIVA: `schedule --daily 7` quiere decir «guarda siete "
       "diarias», y programarla apagada no significaría nada. Para apagarla sin perder lo "
       "puesto, «--off»; para quitarla del todo, «--clear»."},
      {"t_sch_det2", "La programación no es un fichero de este programa: son PROPIEDADES del dataset "
       "—`org.zfsmgr:schedule-*`—, así que sobrevive a reinstalar el cliente y viaja con el pool "
       "si se exporta. Se pueden ver con «ls +properties»."},
      {"t_sch_det3", "Quien hace los snapshots es el daemon de esa máquina (zfsmgr-agent), que repasa "
       "las programaciones cada cinco minutos, no este programa: si no está instalado "
       "(«install-daemon»), la programación queda escrita y no pasa nada. Para nivelar, ese "
       "daemon tiene que llegar por su cuenta al del destino: «peers --listen» en el destino y "
       "«peers --push» en el origen. Las reglas se comprueban ANTES de escribir nada: una "
       "activada que no guarde ninguno —todas las clases a 0— haría snapshots y los borraría."},
      {"t_sch_det4", "«schedule status» dice qué pasó en la última pasada de cada programación: el "
       "snapshot, la poda, la nivelación y la poda del destino, y si algo falló, cuándo y por qué. "
       "Sin argumento, la conexión en la que se está; con -a, todas; o una por su nombre. Al "
       "arrancar el intérprete se comprueba lo mismo en segundo plano y se avisa en una línea."},
      {"t_sch_det5b", "«schedule run» hace AHORA la pasada de este dataset —snapshots que toquen y "
       "poda— y enseña lo que hizo. La nivelación va aparte, como un TRABAJO del daemon: sale en "
       "«jobs», se sigue con «job <id>» y se para con «job cancel <id>». Con «--wait», se espera "
       "aquí a que acabe. Una nivelación cancelada no se reintenta sola: espera al siguiente "
       "snapshot o a otro «schedule run»."},
      {"t_sch_det6b", "Nivelar deja el destino con los mismos snapshots que el origen: manda con "
       "«zfs send -I» desde el último común —buscado por guid; si el origen ya lo podó, desde su "
       "bookmark, en dos pasos—, y poda en el destino los "
       "snapshots programados que el origen ya no tiene. Los manuales del destino no se tocan, y "
       "si el destino tiene snapshots propios por detrás del último común no se manda nada: "
       "«zfs recv -F» los destruiría."},
      {"t_sch_det7", "Si el dataset no ha cambiado desde el último snapshot de una clase, no se hace "
       "otro: se renombra aquel al nombre nuevo, y la retención no gasta una plaza en algo que no "
       "aporta nada. Con atime=on, leer ficheros ya cuenta como cambio."},
      {"t_sch_det8b", "La poda no deja a la nivelación sin base. Tras cada nivelación el origen "
       "guarda un bookmark «zfsmgr-level:<conexión>:<dataset>» en el snapshot nivelado, y con él la "
       "poda ya puede borrar ese snapshot: la siguiente nivelación sale del bookmark. Con "
       "--recursive no hay bookmark —«zfs send -R» no sale de uno— y la poda no borra la base "
       "aunque quede fuera de la retención. Así, con el destino caído unos días, al volver se pone "
       "al día solo."},
      {"t_sch_det9", "Una máquina que TRAE (--origin) guarda la base de su copia en el origen como "
       "un bookmark «zfsmgr-pull:<uid>:<su dataset, con «:» en vez de «/»>», no como un hold: el "
       "origen poda con libertad y la siguiente traída sale del bookmark. En el origen, «--pullers» "
       "los lista y «--release-puller <etiqueta>» borra el de esa copia (o suelta el hold que "
       "dejara una traída cortada a medias)."}},
     Objetivo::Dataset,
     // `status` y `run` son palabras de la orden, como `cancel` en `job`; «status» lleva
     // detrás, opcionalmente, el nombre de una conexión.
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::CeroOMas}}},
    {"overview", {"t_grupo_snapshots", "Snapshots"}, {"t_ov_uso", "[-a]"},
     {"t_ov_res", "Cómo está una máquina, o todas: lo que necesita atención."},
     {{{"t_ov_a", "-a"}, {"t_ov_a_q", "Todas las conexiones, a la vez."}}},
     {{"t_ov_det1", "Por máquina: si responde, la versión de su daemon, sus pools con salud y "
       "ocupación, sus programaciones (al día, pendientes o con error) y sus trabajos en "
       "curso. Al final, los avisos ya redactados: un pool degradado o casi lleno, una "
       "programación que falla, un daemon anticuado, una máquina que no responde."},
      {"t_ov_det2", "En JSON cada estado es un código fijo (ok, warning, error, pending), "
       "igual en cualquier idioma; los textos de los avisos van en el idioma elegido."}},
     Objetivo::Cualquiera, {}},
    {"schedules", {"t_grupo_snapshots", "Snapshots"}, {"t_schs_uso2", "[-a]"},
     {"t_schs_res", "Qué hay programado en esta máquina."},
     {{{"t_schs_a", "-a"}, {"t_schs_a_q", "En todas las conexiones, no solo en esta."}}},
     {{"t_schs_det2", "Por omisión mira SOLO la máquina actual: con -a hay que preguntarle a cada "
       "una, y una apagada se cobra su plazo de espera entero — justo cuando uno está "
       "mirando por qué algo no salió."}},
     Objetivo::None_, {}},
    {"change-key", {"t_dataset_105268", "Datasets"}, {"t_ck_uso", "[--password-fd <n>]"},
     {"t_ck_res", "Cambia la frase de paso de un dataset cifrado."},
     {{{"t_edit_pfd", "--password-fd <n>"}, {"t_ck_fd_q", "La frase nueva, por descriptor. Sin ella se "
       "teclea, y se pide dos veces."}}},
     {{"t_ck_det1", "La frase NUNCA viaja por argumento: iría en el argv del proceso y se vería con "
       "`ps` en las dos máquinas. Va cifrada dentro de la petición al daemon, que se la da "
       "a `zfs change-key` por la entrada estándar."},
      {"t_ck_det2", "El dataset tiene que tener la clave CARGADA: sobre uno bloqueado, `zfs` no puede "
       "cambiar nada. Si hace falta, primero «load-key»."},
      {"t_ck_det3", "Cambia la frase de ESTE dataset. Los que heredan su clave la siguen heredando; "
       "para eso no hay que hacer nada más."}},
     Objetivo::Dataset, {}},

    // --- Instantáneas
    {"rollback", {"t_grupo_snapshots", "Snapshots"}, {"t_nombre_f_r_74bf0b", "[@<nombre>] [-f|-r|-R]"},
     {"t_vuelve_el__e58a57", "Vuelve el dataset al estado de un snapshot, DESCARTANDO lo posterior."}, {}, {},
     Objetivo::Snapshot,
     {},
     {{"-r", false, {"t_nat_rollback_r", "Destruye los snapshots posteriores a ese."}}, {"-R", false, {"t_nat_rollback_Rmay", "Y además los clones que dependan de ellas."}}, {"-f", false, {"t_nat_rollback_f", "Fuerza el desmontaje de los clones."}}}},
    {"clone", {"t_grupo_snapshots", "Snapshots"}, {"t_clone_uso2", "<nuevo> [prop=valor...] [-p] [-u] [--from <@snapshot>]"},
     {"t_crea_un_da_97befd", "Crea un dataset a partir de un snapshot."},
     {{{"t_from_inst_17782f", "--from <@inst>"}, {"t_cu_l_se_cl_b311bf", "Cuál se clona. Sin ella, el sitio actual."}},
      {{"t_prop_valor_4ef240", "prop=valor"}, {"t_clone_props_q", "Propiedades del clon."}}},
     {{"t_clone_det1", "Un nombre RELATIVO cuelga del dataset del snapshot: estando en "
       "`tank/datos@ayer`, «clone copia» deja `tank/datos/copia`. Para ponerlo en otro "
       "sitio se da el nombre ZFS entero: «clone tank/copia»."},
      {"t_clone_det2", "El clon comparte los bloques con el snapshot, así que al principio no ocupa "
       "casi nada — y ese snapshot NO se puede destruir mientras el clon exista. Para "
       "romper esa atadura está «promote»."},
      {"t_clone_det3", "Ejemplo:\n"
       "  cd /casa/tank/datos@ayer\n"
       "  clone recuperado\n"
       "o desde cualquier sitio: «clone tank/recuperado --from /casa/tank/datos@ayer»."}},
     Objetivo::Snapshot,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::UnaOMas}},
     {{"-p", false, {"t_nat_clone_p", "Crea también los padres que falten."}}, {"-u", false, {"t_nat_clone_u", "No lo monta al crearlo."}}}},
    {"holds", {"t_grupo_snapshots", "Snapshots"}, {"t_destino_132a32", "[destino]"}, {"t_las_retenc_db1367", "Los holds de un snapshot."}, {}, {},
     Objetivo::Snapshot,
     {}},
    {"hold", {"t_grupo_snapshots", "Snapshots"}, {"t_etiqueta_r_8becce", "<etiqueta> [-r]"},
     {"t_pone_una_r_c46735", "Pone un hold: impide borrar el snapshot hasta quitarlo."}, {}, {},
     Objetivo::Snapshot,
     {{"etiqueta", Ranura::Tipo::Texto, Ranura::Cuantas::Una}},
     {{"-r", false, {"t_nat_hold_r", "También en los snapshots de los descendientes."}}}},
    {"release", {"t_grupo_snapshots", "Snapshots"}, {"t_etiqueta_r_8becce", "<etiqueta> [-r]"}, {"t_quita_una__478a77", "Quita un hold."}, {}, {},
     Objetivo::Snapshot,
     {{"etiqueta", Ranura::Tipo::Texto, Ranura::Cuantas::Una}},
     {{"-r", false, {"t_nat_release_r", "También en los snapshots de los descendientes."}}}},
    {"diff", {"t_grupo_snapshots", "Snapshots"}, {"t_hasta_from_64dcd2", "<@hasta> [--from <@desde>]"},
     {"t_qu_cambi_e_bca99a", "Qué cambió entre dos puntos del mismo dataset."},
     {{{"t_from_inst_17782f", "--from <@inst>"}, {"t_el_punto_d_3efe61", "El punto de partida. Sin ella, el sitio actual."}}}, {},
     Objetivo::DatasetOInstantanea,
     {{"destino", Ranura::Tipo::Url, Ranura::Cuantas::Una, Objetivo::Dataset}}},

    // --- Pools
    {"status", {"t_pools_2fd96d", "Pools"}, {"t_pool_destino", "[<pool>]"}, {"t_el_estado__f8428b", "El estado detallado del pool, tal y como lo da zpool."}, {}, {},
     Objetivo::Pool,
     {}},
    {"history", {"t_pools_2fd96d", "Pools"}, {"t_pool_destino", "[<pool>]"}, {"t_qu_se_le_h_a13b5d", "Qué se le ha hecho al pool y cuándo."}, {}, {},
     Objetivo::Pool,
     {}},
    {"scrub", {"t_pools_2fd96d", "Pools"}, {"t_pool_stop_pause", "[<pool>] [stop|pause]"}, {"t_verifica_t_9c1250", "Verifica todo el contenido del pool."}, {}, {},
     Objetivo::Pool,
     {{"fase", Ranura::Tipo::Palabra, Ranura::Cuantas::Opcional, Objetivo::None_,
       {"start", "stop", "cancel", "pause", "suspend"}}},
     {{"-e", false, {"t_nat_scrub_e", "Solo los ficheros con errores ya conocidos."}}, {"-s", false, {"t_nat_scrub_s", "Para el que esté en marcha."}}, {"-p", false, {"t_nat_scrub_p", "Lo pausa; se reanuda volviendo a lanzarlo."}}, {"-C", false, {"t_nat_scrub_Cmay", "Continúa desde el último punto guardado."}}, {"-E", true, {"t_nat_scrub_Emay", "Hasta esa fecha («AAAA-MM-DD [HH:MM]»)."}}, {"-S", true, {"t_nat_scrub_Smay", "Desde esa fecha («AAAA-MM-DD [HH:MM]»)."}}, {"-w", false, {"t_nat_scrub_w", "Espera aquí a que termine."}}, {"-a", false, {"t_nat_scrub_a", "En todos los pools de la máquina."}}}},
    {"trim", {"t_pools_2fd96d", "Pools"}, {"t_stop_vdev_on", "[stop|pause] [<vdev>] [--on <pool>]"}, {"t_avisa_a_lo_5d27bd", "Avisa a los discos de qué bloques sobran."},
     {}, {},
     Objetivo::Pool,
     {{"fase", Ranura::Tipo::Palabra, Ranura::Cuantas::Opcional, Objetivo::None_,
       {"start", "stop", "cancel", "pause", "suspend"}},
      {"disco", Ranura::Tipo::Vdev, Ranura::Cuantas::Opcional}},
     {{"-d", false, {"t_nat_trim_d", "Borrado SEGURO: pide al disco que borre de verdad."}}, {"-w", false, {"t_nat_trim_w", "Espera aquí a que termine."}}, {"-r", true, {"t_nat_trim_r", "Ritmo máximo, en bytes por segundo."}}, {"-c", false, {"t_nat_trim_c", "Cancela el que esté en marcha."}}, {"-s", false, {"t_nat_trim_s", "Lo suspende."}}, {"-a", false, {"t_nat_trim_a", "En todos los pools de la máquina."}}}},
    {"initialize", {"t_pools_2fd96d", "Pools"}, {"t_stop_vdev_on", "[stop|pause] [<vdev>] [--on <pool>]"}, {"t_escribe_en_8e9d25", "Escribe en el espacio no usado."}, {},
     {},
     Objetivo::Pool,
     {{"fase", Ranura::Tipo::Palabra, Ranura::Cuantas::Opcional, Objetivo::None_,
       {"start", "stop", "cancel", "pause", "suspend"}},
      {"disco", Ranura::Tipo::Vdev, Ranura::Cuantas::Opcional}},
     {{"-c", false, {"t_nat_initialize_c", "Cancela la que esté en marcha."}}, {"-s", false, {"t_nat_initialize_s", "La suspende."}}, {"-u", false, {"t_nat_initialize_u", "Deshace la marca de inicializado."}}, {"-w", false, {"t_nat_initialize_w", "Espera aquí a que termine."}}, {"-a", false, {"t_nat_initialize_a", "En todos los pools de la máquina."}}}},
    {"clear", {"t_pools_2fd96d", "Pools"}, {"t_vdev_on", "[<vdev>] [--on <pool>]"}, {"t_pone_a_cer_41359a", "Pone a cero los errores contados."}, {},
     {{"t_clear_det", "PREGUNTA antes, aunque no destruya datos: se escribe `clear` queriendo limpiar el "
      "terminal, y entonces se pierde la cuenta de errores de un pool —que es justo lo que "
      "uno estaba mirando— sin haberlo pedido. Para limpiar la pantalla, «cls»."}},
     Objetivo::Pool,
     {{"disco", Ranura::Tipo::Vdev, Ranura::Cuantas::Opcional}},
     {{"--power", false, {"t_nat_clear_power", "Enciende el disco por su indicador de fallo, si el equipo lo permite."}}, {"-n", false, {"t_nat_clear_n", "Ensayo: dice si se podría recuperar, sin tocar nada."}}, {"-F", false, {"t_nat_clear_Fmay", "Modo recuperación: descarta las últimas transacciones."}}}},
    {"flush", {"t_pools_2fd96d", "Pools"}, {"t_pool_destino", "[<pool>]"},
     {"t_flush_res", "Fuerza la escritura de lo pendiente del pool (`zpool sync`)."},
     {}, {{"t_flush_det", "Se llamaba `sync`, que es como se llama en `zpool`. Se cambió porque en la "
      "interfaz «Sincronizar» es OTRA cosa —copiar el contenido de un dataset a otro con "
      "rsync—, y tener la misma palabra para las dos era una trampa: la de pool tarda un "
      "instante y la otra puede tardar horas."},
      {"t_pool_arg_det2", "Las órdenes de pool aceptan el pool como primer argumento, salvo trim, "
      "initialize y clear, cuyo argumento es un vdev: a esas el pool se les da con --on. Sin él, "
      "actúan sobre el sitio actual, que tiene que ser un pool. Las palabras start, stop, cancel, "
      "pause y suspend son siempre la fase: `scrub stop` no busca un pool llamado «stop», y "
      "`clear sda1` es un vdev del pool actual."}},
     Objetivo::Pool,
     {}},
    {"upgrade", {"t_pools_2fd96d", "Pools"}, {"t_pool_destino", "[<pool>]"}, {"t_sube_la_ve_b9cca7", "Sube la versión del pool. NO se puede deshacer."}, {}, {},
     Objetivo::Pool,
     {},
     {{"-v", false, {"t_nat_upgrade_v", "Enseña qué características admite esta versión."}}, {"-a", false, {"t_nat_upgrade_a", "En todos los pools de la máquina."}}}},
    {"reguid", {"t_pools_2fd96d", "Pools"}, {"t_pool_destino", "[<pool>]"}, {"t_cambia_el__4a3340", "Cambia el identificador único del pool."}, {}, {},
     Objetivo::Pool,
     {},
     {{"-g", true, {"t_nat_reguid_g", "El identificador nuevo, en vez de uno al azar."}}}},
    {"export", {"t_pools_2fd96d", "Pools"}, {"t_pool_f", "[<pool>] [-f]"}, {"t_lo_desmont_64239f", "Lo desmonta y lo suelta, para llevarlo a otra máquina."}, {},
     {},
     Objetivo::Pool,
     {},
     {{"-a", false, {"t_nat_export_a", "Exporta todos los pools importados."}}, {"-f", false, {"t_nat_export_f", "Fuerza el desmontaje de sus datasets."}}}},
    {"import", {"t_pools_2fd96d", "Pools"}, {"t_pool_as_nu_2706a5", "[<pool>] [--as <nuevo>] [-f]"},
     {"t_importa_un_2c9f21", "Importa un pool. Sin nombre, enseña los que hay disponibles."},
     {{{"t_as_nuevo_c017c7", "--as <nuevo>"}, {"t_lo_importa_bd9394", "Lo importa con otro nombre."}}}, {},
     Objetivo::Conexion,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::Opcional}},
     {{"-d", true, {"t_nat_import_d", "Dónde buscar: un directorio o un dispositivo."}}, {"-D", false, {"t_nat_import_Dmay", "Solo los pools destruidos."}}, {"-o", true, {"t_nat_import_o", "Opciones de montaje, o «propiedad=valor» del pool."}}, {"-c", true, {"t_nat_import_c", "Buscar en ese fichero de caché en vez de en los discos."}}, {"-l", false, {"t_nat_import_l", "Pide las claves de cifrado que hagan falta."}}, {"-f", false, {"t_nat_import_f", "Fuerza aunque parezca en uso por otra máquina."}}, {"-m", false, {"t_nat_import_m", "Admite importarlo con el log ausente."}}, {"-N", false, {"t_nat_import_Nmay", "Lo importa SIN montar ningún sistema de ficheros."}}, {"-R", true, {"t_nat_import_Rmay", "Raíz alternativa donde montarlo."}}, {"-F", false, {"t_nat_import_Fmay", "Modo recuperación: descarta las últimas transacciones."}}, {"-n", false, {"t_nat_import_n", "Con -F, ensayo: dice si se podría, sin hacerlo."}}, {"-t", false, {"t_nat_import_t", "El nombre nuevo es temporal, solo hasta el próximo arranque."}}, {"--rewind-to-checkpoint", false, {"t_nat_import_rewind_mayto_maycheckpoint", "Vuelve al punto de control guardado en el pool."}}}},

    // --- Permisos
    {"allow", {"t_permisos_d_3db5da", "Permisos delegados"}, {"t_user_u_per_9cf888", "[--user <u>] <permisos...>"},
     {"t_delega_per_60be91", "Delega permisos. Sin argumentos, los LISTA."},
     {{{"t_user_u_gro_b011b8", "--user <u> / --group <g>"}, {"t_a_qui_n_1cc417", "A quién."}},
      {{"t_everyone_0de5e3", "--everyone"}, {"t_a_todos_2ed0f3", "A todos."}},
      {{"t_set_nombre_828345", "--set @<nombre>"}, {"t_a_un_conju_58094e", "A un conjunto con nombre."}},
      {{"t_local_91441b", "--local"}, {"t_solo_en_es_4019d0", "Solo en este dataset."}},
      {{"t_descend_8f0ee4", "--descend"}, {"t_solo_en_lo_9b33ba", "Solo en los descendientes."}},
      {{"t_create_488177", "--create"}, {"t_solo_en_lo_9dcb23", "Solo en los que se creen a partir de ahora."}}},
     {},
     Objetivo::Dataset,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::CeroOMas}}},
    {"unallow", {"t_permisos_d_3db5da", "Permisos delegados"}, {"t_user_u_per_e1742b", "[--user <u>] [permisos...]"},
     {"t_retira_per_6104b6", "Retira permisos. Sin lista de permisos, TODOS los de ese destinatario."},
     {{{"t_user_u_gro_b011b8", "--user <u> / --group <g>"}, {"t_a_qui_n_1cc417", "A quién."}},
      {{"t_everyone_0de5e3", "--everyone"}, {"t_a_todos_2ed0f3", "A todos."}},
      {{"t_set_nombre_828345", "--set @<nombre>"}, {"t_a_un_conju_58094e", "A un conjunto con nombre."}},
      {{"t_local_91441b", "--local"}, {"t_unallow_local_q", "Lo delegado solo en este dataset."}},
      {{"t_descend_8f0ee4", "--descend"}, {"t_unallow_descend_q", "Lo delegado solo en los descendientes."}},
      {{"t_create_488177", "--create"}, {"t_unallow_create_q", "Lo que se concede al crear."}},
      {{"t_r_90cdb7", "-r"}, {"t_tambi_n_en_33e099", "También en los descendientes."}}}, {},
     Objetivo::Dataset,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::CeroOMas}}},

    // --- Acciones
    {"cp", {"t_acciones_79bd0e", "Acciones"},
     {"t_cp_uso2", "<origen>... <destino> [--as <nombre>] [--check] [--wait]"},
     {"t_cp_res", "Copia ficheros y directorios de un sitio a otro."},
     {{{"t_cp_as", "--as <nombre>"},
       {"t_cp_as_q", "Con qué nombre aterriza en el destino. Sin ella, el suyo."}},
      {{"t_cp_check", "--check"}, {"t_cp_check_q", "Simula y enseña qué haría, sin tocar nada."}},
      {{"t_cp_wait", "--wait"},
       {"t_cp_wait_q", "Espera aquí a que termine, en vez de devolver el trabajo."}}},
     {{"t_cp_det1", "Los dos extremos se nombran igual, y admiten cuatro formas:\n"
       "  zfsm://maq/pool/ds                un dataset entero\n"
       "  zfsm://maq/pool/ds+content/sub    un subárbol suyo\n"
       "  zfsm://maq+path/var/tmp/x         una ruta suelta de esa máquina\n"
       "  /var/tmp/x                        atajo de la máquina de aquí"},
      {"t_cp_det2b", "Como el `cp` de toda la vida: si el destino es un directorio, se copia DENTRO con su nombre (`cp A B` deja `B/A`; `--as` le pone otro). Si no existe, el destino ES la copia: un fichero se copia con ese nombre y un directorio crea ese directorio con su contenido. Si es un fichero, otro fichero lo sobrescribe."},
      {"t_cp_det3", "NUNCA borra. Para que el destino acabe idéntico al origen, borrado "
       "incluido, está `rsync --delete`."},
      {"t_cp_det4b", "Con varios orígenes el destino tiene que ser un directorio que exista. Y siempre tiene que existir el directorio donde va a aterrizar: no se crea un árbol entero por una errata."},
      {"t_cp_det5b", "Entre máquinas va de agente a agente, con delta y sin shell de por medio, un "
       "envío por origen. Dentro de una máquina, con el motor propio y UN solo trabajo aunque "
       "sean varios orígenes."},
      {"t_cp_det6b", "Se conservan el modo, las fechas, el propietario y el grupo, también entre "
       "máquinas, y las ACL y los atributos extendidos donde el sistema de destino los admite: "
       "lo que allí no cabe se avisa. El dueño se resuelve POR NOMBRE en el destino —el número "
       "1000 es una persona aquí y otra allí— y solo se cae al número si ese nombre no existe."}},
     Objetivo::None_,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::UnaOMas}}},
    {"rsync", {"t_acciones_79bd0e", "Acciones"}, {"t_rsync_uso", "<destino> [--delete] [--check] [--wait]"},
     {"t_rsync_res", "Sincroniza FICHEROS de un árbol montado con otro («Sincronizar» de la interfaz)."},
     {{{"t_rsync_del", "--delete"}, {"t_rsync_del_q", "Borra en el destino lo que ya no está en el origen."}},
      {{"t_rsync_check", "--check"}, {"t_rsync_check_q", "Simula y enseña qué haría, sin tocar nada."}},
      {{"t_wait_flag", "--wait"}, {"t_wait_flag_q", "Espera aquí a que termine, en vez de devolver el trabajo."}}},
     {{"t_rsync_det", "Copia FICHEROS, no snapshots: da igual si lo que hay debajo son datasets o "
      "directorios corrientes, mientras esté montado. Para mandar un snapshot está `send`."},
      {"t_rsync_det2", "Sin `--delete` solo añade y actualiza; lo que sobre en el destino se queda. Con "
      "`--delete` el destino acaba idéntico al origen, y eso INCLUYE borrar."},
      {"t_rsync_det3", "Vale entre máquinas distintas: el árbol va de agente a agente, sin `tar` ni "
      "shell de por medio."},
      {"t_rsync_det4", "`+content/<subruta>` acota el origen a ese subárbol, y `+content/{a,b}` copia "
      "varios de una vez. Con varios orígenes se rechaza `--delete`: cada uno borraría lo que acaba "
      "de dejar el anterior."},
      {"t_rsync_det5", "Cualquiera de los dos extremos puede ser una ruta suelta de la máquina, "
      "`zfsm://maq+path/var/datos`, fuera de cualquier dataset. Como destino tiene que existir y "
      "ser un directorio."},
      {"t_rsync_det6", "No usa el `rsync` del sistema: es la copia propia del agente, dentro de una "
      "máquina y entre máquinas. Conserva dueño (por nombre), modo, fechas al nanosegundo, enlaces "
      "simbólicos y duros, ficheros especiales, huecos, ACL y atributos extendidos, y da por igual lo "
      "que coincide en tamaño y fecha. Si el destino es de otro sistema, avisa de lo que allí no cabe "
      "(una ACL de Linux en FreeBSD, cualquier ACL en Windows). `--check` lista un cambio por línea: "
      "`+` nuevo, `!` cambia de tipo, `>` contenido, `.` solo metadatos, `-` se borra."}},
     Objetivo::Cualquiera,
     {{"destino", Ranura::Tipo::Url, Ranura::Cuantas::Una, Objetivo::Dataset}}},
    {"breakdown", {"t_acciones_79bd0e", "Acciones"},
     {"t_bd_uso", "<subdir> <dataset-nuevo> [<subdir> <dataset-nuevo>...]"},
     {"t_bd_res", "Convierte un SUBDIRECTORIO en un dataset hijo que ocupa su sitio."},
     {{{"t_bd_subdir", "<subdir>"},
       {"t_bd_subdir_q", "Un directorio CORRIENTE de dentro del dataset, no un dataset. Se escribe "
        "relativo a su punto de montaje."}},
      {{"t_bd_nuevo", "<dataset-nuevo>"},
       {"t_bd_nuevo_q", "El dataset hijo que va a sustituirlo, relativo al dataset actual."}},
      {{"t_wait_flag", "--wait"}, {"t_wait_flag_q", "Espera aquí a que termine, en vez de devolver el trabajo."}},
      {{"t_bd_list", "--list"}, {"t_bd_list_q2", "Enseña los directorios que se pueden desglosar, con lo que ocupan y cuántos ficheros tienen debajo, sin cambiar nada. Solo el primer nivel; los datasets hijos no se cuentan."}},
      {{"t_bd_depth", "--depth <n>"}, {"t_bd_depth_q", "Con --list: hasta n niveles de directorios."}},
      {{"t_r_90cdb7", "-r"}, {"t_bd_r_q", "Con --list: todos los niveles."}}},
     {{"t_bd_det1", "Los argumentos van en PARES: cada subdirectorio con el nombre del dataset que "
       "lo sustituye. El contenido no se mueve de sitio para quien mira desde fuera: donde "
       "había un directorio queda un dataset con lo mismo dentro, y ya con sus propiedades, "
       "sus snapshots y su cuota."},
      {"t_bd_det2", "El nombre NO tiene que reflejar la ruta: crear un dataset solo exige que exista "
       "su padre por nombre, así que `breakdown a/b/c a:b:c` convierte el de tres niveles "
       "sin convertir `a` ni `b`."},
      {"t_bd_det3", "Cada byte se mueve UNA vez y los originales se borran al final, cuando todas "
       "las copias están verificadas: si algo falla a mitad, lo original sigue intacto. Por "
       "eso conviene dejarlo como TRABAJO —sin --wait— cuando hay volumen: se sigue con "
       "«job <id>» y el intérprete queda libre."},
      {"t_bd_det4", "Ejemplo, estando en zfsm://fc16/tank/media:\n"
       "  breakdown fotos fotos videos videos\n"
       "deja tank/media/fotos y tank/media/videos donde había dos directorios."},
      {"t_bd_det5", "Con el dataset SIN MONTAR —un sistema arrancable con mountpoint=/, que no se puede "
       "montar en su sitio—, se monta en un directorio temporal mientras dura y después se le "
       "devuelve su punto de montaje, con su origen (recibido, heredado…), sin montar nada. "
       "Los hijos nuevos HEREDAN el suyo con canmount=on: al volver el padre a /, quedan en "
       "/usr, /var…, que es donde los monta ese sistema al arrancar. No en Windows."},
      {"t_bd_det6", "Por eso mismo, si el pool se importa solo al arrancar ESTA máquina, «zfs mount -a» "
       "montaría esos hijos encima de los suyos: la confirmación lo avisa con las dos salidas "
       "(importarlo con -N, o cachefile=none). Si una operación se corta a medias, "
       "«repair-mounts» devuelve el dataset a su sitio."}},
     Objetivo::Dataset,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::CeroOMas}}},
    {"assemble", {"t_acciones_79bd0e", "Acciones"}, {"t_hijo_hijo_9a4172", "<dataset-hijo> [<dataset-hijo>...]"},
     {"t_lo_contrar_b80d3f", "Lo contrario de breakdown: devuelve un dataset hijo a ser un directorio."},
     {{{"t_wait_flag", "--wait"}, {"t_wait_flag_q", "Espera aquí a que termine, en vez de devolver el trabajo."}}},
     {{"t_los_hijos__aa9ae2", "Los hijos se pueden dar con nombre relativo: se completan con el dataset actual."},
      {"t_as_det2", "Con el dataset SIN MONTAR, igual que breakdown: en un temporal mientras dura, y "
       "después su punto de montaje de vuelta, sin montar nada. Se niega si alguno de los hijos "
       "a reintegrar tiene punto de montaje PROPIO: se montaría en esa ruta de esta máquina."}},
     Objetivo::Dataset,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::UnaOMas}}},
    {"todir", {"t_acciones_79bd0e", "Acciones"}, {"t_directorio_9d9336", "<directorio-destino>"},
     {"t_vuelca_el__e8430a", "Vuelca el contenido del dataset a un directorio corriente."},
     {{{"t_delete_sou_f4bf01", "--delete-source"}, {"t_destruye_e_228abc", "Destruye el dataset de origen al terminar."}},
      {{"t_wait_flag", "--wait"}, {"t_wait_flag_q", "Espera aquí a que termine, en vez de devolver el trabajo."}}},
     {},
     Objetivo::Dataset,
     {{"ruta", Ranura::Tipo::Ruta, Ranura::Cuantas::Una}}},
    {"fromdir", {"t_acciones_79bd0e", "Acciones"}, {"t_directorio_09a389", "<directorio-origen>"},
     {"t_vuelca_un__c2bd33", "Vuelca un directorio DENTRO del dataset actual. El origen puede estar en otra máquina."},
     {{{"t_from_url_325aa2", "--from <url>"}, {"t_la_m_quina_cdb6da", "La máquina de la que sale el directorio."}},
      {{"t_subdir_rel_363111", "--subdir <rel>"}, {"t_d_nde_deja_f3173a", "Dónde dejarlo dentro del dataset."}},
      {{"t_fromdir_delete_source", "--delete-source"}, {"t_fromdir_delete_source_q", "Borra el directorio de origen, solo si la copia se verifica sin ninguna diferencia."}}},
     {{"t_no_es_la_i_ace907", "NO es la inversa de todir, aunque el nombre lo sugiera: la inversa de todir es "
      "assemble. Esto crea el contenido de un dataset A PARTIR de un directorio."},
      {"t_fromdir_camino", "Primero prueba el árbol de agente a agente: el destino prepara el directorio "
      "y el origen le manda el árbol, sin que los datos pasen por esta máquina. Si no se puede, "
      "sigue por una tubería tar entre las dos máquinas, y lo dice. «--delete-source» solo borra "
      "tras copiar por el árbol y comprobar que no queda ninguna diferencia: por la tubería no se "
      "puede verificar, y no borra nada."}},
     Objetivo::Dataset,
     {{"ruta", Ranura::Tipo::Ruta, Ranura::Cuantas::Una}}},

    // --- Transferencias
    {"send", {"t_transferen_bb3ab8", "Transferencias entre máquinas"}, {"t_destino_bb3347", "<destino>"},
     {"t_manda_una__2d0418", "Manda un snapshot a otro dataset, aquí o en otra máquina."},
     {{{"t_from_insta_ce64b3", "--from <@snapshot>"}, {"t_qu_se_mand_f75c70", "Qué se manda. Sin ella, el sitio actual. También un fichero con un flujo."}},
      {{"t_base_insta_074a40", "--base <@snapshot|#bookmark>"}, {"t_solo_viaja_e40f1d", "Solo viaja lo que cambió desde ahí («Nivelar»). Desde un bookmark, sin los snapshots intermedios."}},
      {{"t_send_level", "--level"}, {"t_send_level_q2", "La base es el snapshot más nuevo que comparten, por guid, o un bookmark del origen que lo marque: lo que hace «Nivelar»."}},
      {{"t_wait_604867", "--wait"}, {"t_espera_aqu_fba1e7", "Espera aquí a que termine, en vez de devolver el trabajo."}},
      {{"t_send_resume", "--resume"}, {"t_send_resume_q", "Si el destino tiene una recepción que se cortó, la continúa desde donde quedó."}},
      {{"t_send_discard", "--discard-partial"}, {"t_send_discard_q", "Si el destino tiene una recepción que se cortó, la DESCARTA —se pierde lo ya recibido— y manda de cero."}},
      {{"t_send_comp", "--comp <gzip|lz4|zstd>[:<nivel>]"}, {"t_send_comp_q", "Con un FICHERO de destino, lo guarda comprimido. Al leer uno con «--from» no hace falta: se reconoce solo."}}},
     {{"t_el_destino_bfb232", "El destino es una URL: puede estar en OTRA máquina."},
      {"t_send_level_det", "«--level» busca la base por su cuenta, así que no va con «--base», con "
       "ficheros ni con «--resume»/«--discard-partial». Si el origen ya podó ese snapshot pero "
       "guarda un bookmark suyo, va en dos pasos: «-i» desde el bookmark hasta el primer snapshot "
       "posterior, y «-I» desde ahí. Con «-R» solo vale un snapshot: «zfs send -R» no sale de un "
       "bookmark."},
      {"t_send_ensayo_det", "«-n» es un ensayo: no lanza ningún trabajo y enseña la estimación de "
       "«zfs send -nv» hecha en el origen, con la base que se usaría de verdad (también la de "
       "«--level»). No va con «--resume», «--discard-partial» ni con un fichero de destino."},
      {"t_send_parcial_det", "Si una recepción se cortó, el destino guarda un testigo para continuarla y no "
       "acepta otro envío hasta que se decida: se avisa y no se toca nada. «--resume» la "
       "continúa con las MISMAS banderas con que empezó —el testigo las lleva dentro—; si "
       "fueron ellas las que la hicieron fallar, «--discard-partial» empieza de cero."},
      {"t_va_como_tr_731e1f", "Va como TRABAJO del daemon, que es lo que permite mandar terabytes y cerrar la "
      "sesión. Se sigue con «job <id>» en la máquina de ORIGEN."},
      {"t_send_ficheros", "Cualquiera de las dos puntas puede ser un FICHERO con el flujo dentro "
       "(«+path/…» o «+content/…»): de destino se vuelca en él, y con «--from» se recibe de él "
       "como si fuera el snapshot. El fichero se escribe con otro nombre y solo toma el suyo "
       "cuando el flujo llegó entero, y solo lo puede leer root. Uno que ya existe se sustituye "
       "previa confirmación; el directorio tiene que existir."},
      {"t_send_ficheros_2", "Un directorio no es un fichero: solo vale si es el punto de "
       "montaje de un dataset, o la raíz de «.zfs/snapshot/<s>» como origen. Con un fichero de "
       "origen no valen «--base», las banderas de zfs send ni «--resume»: el flujo ya se hizo."},
      {"t_send_windows_no", "El extremo de ZFS no puede estar en Windows: allí el flujo no "
       "está portado. Un fichero en Windows sí vale."},
      {"t_send_comp_det", "La compresión la hace la máquina del FICHERO, al escribirlo o al "
       "leerlo, y el extremo de ZFS recibe o manda el flujo crudo. Niveles: gzip 1–9 (6 por "
       "omisión), lz4 0–12 (0, el rápido; de 3 en adelante es HC) y zstd 1–19 (3). Al leer, el "
       "formato se reconoce por los primeros bytes y no por la extensión, que puede mentir; un "
       "fichero comprimido cortado o dañado falla con su motivo antes de que «zfs recv» lo "
       "acepte."},
      {"t_send_comp_det2", "Con «-c» o «-w» los bloques ya viajan comprimidos o cifrados, y "
       "volver a comprimirlos apenas gana: se avisa, pero se hace."}},
     Objetivo::Snapshot,
     {{"destino", Ranura::Tipo::Url, Ranura::Cuantas::Una, Objetivo::Dataset}},
     nativasDeSend()},

    // --- Trabajos
    {"jobs", {"t_trabajos_e_ae8ad9", "Trabajos en segundo plano"}, {"t_jobs_uso3", "[-a] [--detail] [--history|--<estado>...]"},
     {"t_jobs_res", "Los trabajos EN CURSO de la máquina."},
     {{{"t_jobs_a", "-a"}, {"t_jobs_a_q", "Los de TODAS las conexiones, en una sola tabla."}},
      {{"t_jobs_detail", "--detail"}, {"t_jobs_detail_q", "Añade qué hace cada uno: qué copia y adónde, qué snapshot manda…"}},
      {{"t_jobs_history", "--history"}, {"t_jobs_history_q", "Todos, incluidos los terminados."}},
      {{"t_jobs_est", "--running / --queued / --done / --failed / --cancelled"},
       {"t_jobs_est_q", "Solo esos estados. Se pueden combinar."}}},
     {{"t_jobs_det", "Sin argumentos salen los que están corriendo o encolados, que es lo que uno "
      "pregunta al teclear «jobs». Un daemon lleva meses en pie y acumula trabajos "
      "terminados: enseñarlos todos convierte la pregunta en buscar entre decenas de "
      "líneas."},
      {"t_jobs_det2", "El filtro se pide por el NOMBRE DEL ESTADO, el mismo que sale en la columna "
      "ESTADO, para no tener que aprender un vocabulario aparte."}},
     Objetivo::None_, {}},
    {"job", {"t_trabajos_e_ae8ad9", "Trabajos en segundo plano"}, {"t_id_cancel__aab412", "<id> | cancel <id>"},
     {"t_el_estado__9c5ecc", "El estado de un trabajo, o su cancelación."},
     {},
     {{"t_cancelar_n_391b27", "Cancelar no deshace lo que ya se hizo."}},
     Objetivo::Conexion,
     // UnaOMas y no Una: la forma de cancelar son DOS palabras —«cancel» y el id— y
     // `cmdJob` las lee así (`lista("texto")[1]`). Declarada como Una, la gramática
     // rechazaba «job cancel <id>» antes de llegar al manejador: la orden estaba escrita
     // en la ayuda, implementada, y no se podía teclear. Lo cazó la prueba de los ejemplos.
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::UnaOMas}}},

    // --- Daemon
    {"repair-mounts", {"t_conexiones_3785cd", "Conexiones"}, {"t_rm_uso", "[--apply]"},
     {"t_rm_res", "Datasets que se quedaron en un punto de montaje temporal."},
     {{{"t_rm_apply", "--apply"}, {"t_rm_apply_q", "Los devuelve a su sitio. Sin ella solo los enseña."}}},
     {{"t_rm_det1", "Algunas acciones —Hacia Dir, Desglosar— mueven un dataset a un punto de montaje "
       "temporal mientras trabajan y lo devuelven al terminar. Si eso se corta a medias "
       "—la máquina se apaga, el proceso muere—, el dataset se queda montado donde no "
       "debe y con su punto real guardado en una propiedad nuestra."},
      {"t_rm_det2", "Sin --apply no toca nada: enseña cuáles están así, con dónde están y dónde "
       "deberían estar. Es la orden que uno quiere ejecutar ANTES de decidir."},
      {"t_rm_det3", "Solo actúa sobre datasets que lleven esa propiedad nuestra, así que no puede "
       "mover uno que esté donde su dueño quiso ponerlo."}},
     Objetivo::Conexion, {}},
    {"authorize-key", {"t_conexiones_3785cd", "Conexiones"}, {"t_ak_uso", "<otra-conexión>"},
     {"t_ak_res", "Autoriza la clave SSH de esta máquina en otra."},
     {},
     {{"t_ak_det1", "Va en el sentido «desde donde estoy, hacia allá»: toma la clave pública de la "
       "máquina en la que se está —o la de «--on»— y la añade al `authorized_keys` de la "
       "que se nombra. Después, la primera puede entrar en la segunda sin contraseña."},
      {"t_ak_det2", "Es idempotente: si la clave ya está, no se duplica."},
      {"t_ak_det3", "Esto NO pasa por el daemon, y no puede: es lo que hay que hacer ANTES de que "
       "haya daemon, porque «install-daemon» necesita entrar por SSH. Por eso es de las "
       "pocas órdenes que siguen mandando shell."}},
     Objetivo::Conexion,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::Una}}},
    {"export-trust", {"t_conexiones_3785cd", "Conexiones"}, {"t_et_uso", "<otra-conexión>"},
     {"t_et_res", "Copia el almacén de confianza a otra máquina."},
     {},
     {{"t_et_det1", "El almacén guarda el material TLS de cada máquina que uno conoce. Llevándolo a "
       "otra, el cliente que se ejecute ALLÍ puede hablar con los mismos daemons sin "
       "volver a aprovisionar nada."},
      {"t_et_det2", "No es lo mismo que «peers --push», y conviene no confundirlas: aquello es para "
       "el DAEMON de esa máquina —para que nivele solo, de madrugada— y esto es para el "
       "CLIENTE que alguien abra allí. Uno va a /etc, el otro al perfil del usuario."},
      {"t_et_det3", "Lleva CLAVES PRIVADAS, así que se pregunta antes: quien las tenga puede hablar "
       "con esos daemons como usted."}},
     Objetivo::Conexion,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::Una}}},
    {"accounts", {"t_permisos_d_3db5da", "Permisos delegados"}, {"t_accounts_uso", "[--groups]"},
     {"t_accounts_res", "Los usuarios de la máquina, o sus grupos: a quién se puede delegar un permiso."},
     {{{"t_accounts_groups", "--groups"}, {"t_accounts_groups_q", "Los grupos en vez de los usuarios."}}},
     {{"t_accounts_det", "Salen de la base de cuentas del sistema —también las de LDAP o NIS, como "
       "con «getent»—, no de un fichero; en Windows, las cuentas locales."}},
     Objetivo::Conexion,
     {}},
    {"peers", {"t_daemon_48e665", "Daemon"}, {"t_peers_uso", "[--push]"},
     {"t_peers_res", "Qué otras máquinas sabe alcanzar el daemon de esta."},
     {{{"t_peers_push", "--push"},
       {"t_peers_push_q", "Le entrega las credenciales de las demás conexiones."}},
      {{"t_peers_role", "--role <pull|full>"},
       {"t_peers_role_q", "Con --push: «pull» entrega solo credenciales de TRAER copias (mirar, recibir, guardar su base); «full», las completas, que es lo que pide nivelar hacia otra máquina."}},
      {{"t_peers_listen", "--listen <0.0.0.0|::|127.0.0.1>"},
       {"t_peers_listen_q", "En qué dirección atiende su daemon. Reinicia el daemon."}},
      {{"t_peers_check", "--check"},
       {"t_peers_check_q", "Prueba, desde el daemon de esta máquina y con sus credenciales, a "
        "hablar con el de cada una de las demás: ok, sin credenciales, no llega o le rechazan."}}},
     {{"t_peers_det1", "Hace falta para NIVELAR una programación contra otra máquina: eso lo hace el "
       "daemon por su cuenta, de madrugada y sin nadie delante, así que las credenciales "
       "tienen que estar en la máquina y no en su portátil."},
      {"t_peers_det2", "Se le entrega, por cada conexión, a dónde llegar y el material TLS de ESA "
       "máquina: cada daemon verifica a sus clientes contra su propio certificado, así que "
       "para hablar con una hay que presentar el suyo. Es lo mismo que guarda el almacén de "
       "confianza del cliente."},
      {"t_peers_det3", "Va cifrado dentro de la petición y queda en un fichero de root con permisos "
       "600: lleva CLAVES PRIVADAS. Quien pueda leerlo puede hacerse pasar por esta máquina "
       "ante las otras, así que se pregunta antes de mandarlo."},
      {"t_peers_det4", "«--listen» hace falta en la máquina que RECIBE una nivelación: por omisión el "
       "daemon solo atiende en 127.0.0.1, y ahí solo llega el cliente porque abre un túnel "
       "SSH — de madrugada no hay quien lo abra. Solo se admite un comodín: atarlo a una "
       "dirección suelta le cortaría el acceso al propio cliente, que entra por el túnel."},
      {"t_peers_det5", "Con el comodín, el puerto del daemon queda alcanzable desde la red, protegido "
       "por mTLS con el certificado de cliente FIJADO. No es una exposición nueva: el "
       "puerto de transferencia ya escucha en todas las interfaces con un testigo de un "
       "solo uso, y está peor protegido que éste."}},
     Objetivo::Conexion, {}},
    {"log", {"t_daemon_48e665", "Daemon"}, {"t_log_uso", "[--lines <n>]"},
     {"t_log_res", "El registro del daemon de esta máquina."},
     {{{"t_log_lines", "--lines <n>"}, {"t_log_lines_q", "Cuántas líneas del final. Por omisión, 200."}}},
     {{"t_log_det", "Es donde queda lo que el daemon hizo por su cuenta: las órdenes que sirvió, los "
       "trabajos que arrancó y por qué falló alguno. Con la aplicación gráfica se veía en su "
       "pestaña; desde el intérprete no había forma de mirarlo."}},
     Objetivo::Conexion, {}},
    {"install-daemon", {"t_daemon_48e665", "Daemon"}, {"t_install_daemon_uso2", "[--on <url>] [-a [--check]] [--force]"},
     {"t_instala_o__7022d3", "Instala o actualiza el daemon y lo arranca con el gestor de servicios del sistema."},
     {{{"t_install_daemon_a", "-a"},
       {"t_install_daemon_a_q", "En TODAS las conexiones conocidas: instala el daemon donde falta y pone "
        "al día el daemon y el zfsmgr-cli donde se han quedado atrás. Lo que está al día o va "
        "por delante no se toca."}},
      {{"t_install_daemon_check", "--check"},
       {"t_install_daemon_check_q", "Con -a: enseña qué haría en cada una, sin tocar nada."}},
      {{"t_install_daemon_force", "--force"},
       {"t_install_daemon_force_q", "Reinstala aunque el daemon tenga trabajos en curso, que se cortan."}}},
     {{"t_install_daemon_cli_det", "También pone al día el zfsmgr-cli de esa máquina, si ya tiene uno: su binario, sus catálogos y los agentes y CLI de todas las plataformas que lleva al lado. Donde no hay CLI no se instala, y no se tocan el enlace que deja el .app en macOS, Windows ni el CLI que se está ejecutando."},
      {"t_no_hay_res_b51cef", "No hay respaldo por guion: si falta el binario nativo de esa plataforma no se "
      "instala nada. Un agente de guion no habla TLS, y dejarlo puesto da una máquina que "
      "PARECE atendida y no lo está."},
      {"t_mac_acceso_disco_ayuda", "En macOS queda UN PASO a mano: concederle «Acceso total al disco» al agente en "
      "Configuración del Sistema → Privacidad y Seguridad, añadiendo "
      "/usr/local/libexec/zfsmgr-agent. Sin eso el agente arranca y contesta STATUS=OK, "
      "pero no ve los discos: no encuentra ningún pool que importar y todo parece bien "
      "menos el resultado."}},
     Objetivo::Conexion, {}},

    {"install-package", {"t_daemon_48e665", "Daemon"},
     {"t_install_package_uso", "--package <dir> [--on <url>] [--no-daemon] [--cli-only] [--force]"},
     {"t_install_package_res", "Instala un paquete de ZFSMgr en esa máquina con su propio instalador: CLI, interfaz y daemon."},
     {{{"t_install_package_dir", "--package <dir>"},
       {"t_install_package_dir_q", "El paquete descomprimido: el directorio zfsmgr-<versión>, o el .jar del instalador descomprimido."}},
      {{"t_install_package_nod", "--no-daemon"},
       {"t_install_package_nod_q", "No toca el daemon de esa máquina."}},
      {{"t_install_package_clio", "--cli-only"},
       {"t_install_package_clio_q", "Sin la interfaz gráfica."}},
      {{"t_install_package_force", "--force"},
       {"t_install_package_force_q", "Actualiza el daemon aunque tenga trabajos en curso, que se cortan."}}},
     {{"t_install_package_det", "El paquete entero viaja por SSH y en la otra máquina se ejecuta SU instalador "
       "—install-linux.sh, install-macos.sh, install-freebsd.sh o install-windows.ps1—, así que queda igual "
       "que instalada a mano: la entrada del menú, el .app o el acceso directo de Windows. El daemon solo se "
       "instala donde hay OpenZFS, y no se actualiza si tiene trabajos en curso salvo con --force."}},
     Objetivo::Conexion, {}},

    // --- Del intérprete
    {"format", {"t_del_int_rp_d5d82a", "Del intérprete"}, {"t_text_tsv_j_5794d8", "[text|tsv|json]"},
     {"t_cambia_el__e00af9", "Cambia el formato de los listados. Sin argumento, dice cuál está puesto."},
     {},
     {{"t_text_es_pa_52ce5c", "text es para leer: columnas alineadas y tamaños legibles. tsv es para guiones: sin "
      "encabezado, tabuladores y columnas fijas en inglés. json añade TIPOS: los números "
      "son números y lo que no aplica es null."}}},
    {"cls", {"t_del_int_rp_d5d82a", "Del intérprete"}, {"", ""},
     {"t_cls_res", "Limpia la pantalla."},
     {}, {{"t_cls_det", "Se llama «cls» y no «clear» porque `clear` ya existe y es la del pool: pone a "
      "cero sus contadores de error. Escribir `clear` esperando limpiar el terminal es "
      "fácil y no era inocuo, así que aquélla pregunta antes."}}},
    {"sessions", {"t_del_int_rp_d5d82a", "Del intérprete"},
     {"t_ses_uso2", "[close <máquina> [--force]]"},
     {"t_ses_res", "Quién más tiene ZFSMgr abierto: interfaces e intérpretes de otras máquinas."},
     {{{"t_ses_force", "--force"},
       {"t_ses_force_q", "Con close: la cierra el daemon de su máquina, para una colgada."}}},
     {{"t_ses_det1", "Cada sesión —la interfaz, o este intérprete en un terminal— se anuncia cada "
       "30 s a los daemons de todas las máquinas a las que llega, y se despide al terminar. "
       "Esta orden les pregunta a todos y junta lo que dicen: la misma sesión vista desde "
       "varias máquinas sale una vez, con todas ellas en LLEGA A."},
      {"t_ses_det2", "Una sesión que se cuelga o cuya máquina se apaga deja de anunciarse, y a "
       "los 90 s los daemons la olvidan solos. En cada máquina solo puede haber una sesión a la "
       "vez, así que la de esta máquina es esta (ESTA = sí)."},
      {"t_ses_det3", "«close <máquina>» le pide que se cierre: se entera en menos de 30 s, se lo "
       "dice a quien la usa y se cierra sola. Con --force la termina el daemon de su máquina, "
       "solo si ese proceso sigue siendo ZFSMgr: para una que no responde."}},
     Objetivo::None_,
     {{"texto", Ranura::Tipo::Texto, Ranura::Cuantas::CeroOMas}}},
    {"master-key", {"t_del_int_rp_d5d82a", "Del intérprete"},
     {"t_mk_uso_c", "[list|add [--label <nombre>]|remove <N>]"},
     {"t_mk_res2", "Llaves de seguridad FIDO2 que abren ZFSMgr además de la contraseña maestra."},
     {{{"t_mk_label", "--label <nombre>"}, {"t_mk_label_q", "Cómo llamarla. Sin ella, el modelo de la llave."}}},
     {{"t_mk_det", "Al arrancar, con una llave registrada conectada, basta con tocarla: ella da un "
       "secreto que abre la clave con la que se cifra la configuración. La contraseña maestra "
       "sigue sirviendo siempre, por si la llave se pierde o no está a mano."},
      {"t_mk_det2", "Registrar pide tocarla dos veces, y su PIN si la llave lo exige. En Windows "
       "la credencial se guarda en la llave: Windows Hello no da el secreto de otro modo."}},
     Objetivo::None_,
     {}},
    {"master-password", {"t_del_int_rp_d5d82a", "Del intérprete"}, {"t_mp_uso", "[--old-fd <n>] [--new-fd <n>]"},
     {"t_mp_res2", "Cambia la contraseña maestra que abre la configuración."},
     {{{"t_mp_old", "--old-fd <n>"}, {"t_mp_old_q2", "La actual, por descriptor, para comprobarla. Sin ella no se pide: la sesión ya está abierta."}},
      {{"t_mp_new", "--new-fd <n>"}, {"t_mp_new_q2", "La nueva, por descriptor. Sin ella se teclea dos veces."}}},
     {{"t_mp_det3", "Los secretos —la contraseña de cada conexión, el material TLS de los daemons— "
       "no están cifrados con la contraseña sino con una clave interna, y la contraseña es una "
       "de las formas de abrir esa clave. Cambiarla solo vuelve a envolver la clave: no se "
       "recifra nada más, y las llaves registradas («master-key») siguen sirviendo."},
      {"t_mp_det2", "Ninguna de las dos viaja por argumento: se teclean sin eco o se pasan por "
       "descriptor. Al terminar, la sesión sigue abierta con la nueva."}},
     Objetivo::None_,
     {}},
    {"yes", {"t_del_int_rp_d5d82a", "Del intérprete"}, {"t_on_off_14009f", "[on|off]"},
     {"t_deja_de_pr_b69a39", "Deja de preguntar antes de lo destructivo, o vuelve a hacerlo."}, {}, {}},
    {"help", {"t_del_int_rp_d5d82a", "Del intérprete"}, {"t_orden_f088c5", "[orden]"},
     {"t_esta_ayuda_346008", "Esta ayuda. Con el nombre de una orden, la suya con todo el detalle."}, {}, {}},
    {"exit", {"t_del_int_rp_d5d82a", "Del intérprete"}, {"", ""}, {"t_salir_tamb_d12c74", "Salir. También «quit» y Ctrl-D."}, {}, {}},
};

}  // namespace

const std::vector<Orden>& ordenes() { return kOrdenes; }

const std::vector<Ejemplo>& ejemplosDe(const std::string& orden) {
    static const std::vector<Ejemplo> vacio;
    const auto it = kEjemplos.find(B::toLowerAscii(B::trim(orden)));
    return it == kEjemplos.end() ? vacio : it->second;
}

const Orden* ordenPorNombre(const std::string& nombre) {
    const std::string n = B::toLowerAscii(B::trim(nombre));
    for (const Orden& o : kOrdenes) {
        if (n == o.nombre) {
            return &o;
        }
    }
    return nullptr;
}

void imprimeAyuda(int ancho) {
    // `help` a secas es un ÍNDICE, no el manual.
    //
    // Sacaba la ficha entera de las cincuenta y tantas órdenes —uso, resumen y todas las
    // opciones—: 239 líneas, que en un terminal de 24 son diez pantallazos y no se lee
    // ninguno. Quien escribe `help` está preguntando «¿qué sé hacer aquí?», y para eso basta
    // el nombre; el detalle ya tiene su sitio en `help <orden>`, que es lo que se pregunta
    // después. Una categoría por línea con sus nombres cabe de un vistazo.
    //
    // Y se AGRUPA de verdad, recorriendo la tabla dos veces. Antes se sacaba la cabecera
    // cuando el grupo cambiaba respecto de la orden ANTERIOR, así que un grupo partido en
    // dos sitios de la tabla salía dos veces: «Conexiones» aparecía una con `devices`,
    // `edit`, `connect`, `disconnect` y `refresh`, y otra, sesenta líneas más abajo, con
    // `repair-mounts`, `authorize-key` y `export-trust`. Leído desde fuera eso son dos
    // categorías distintas que se llaman igual.
    std::vector<std::string> orden_de_grupos;   // por PRIMERA aparición, no alfabético
    std::map<std::string, std::vector<std::string>> porGrupo;
    for (const Orden& o : kOrdenes) {
        const std::string clave = o.grupo.clave;
        if (porGrupo.find(clave) == porGrupo.end()) {
            orden_de_grupos.push_back(clave);
        }
        porGrupo[clave].push_back(o.nombre);
    }
    // El rótulo se busca una vez por grupo; la clave es la misma en todas sus entradas.
    std::map<std::string, const Orden*> muestra;
    for (const Orden& o : kOrdenes) {
        muestra.emplace(o.grupo.clave, &o);
    }

    std::fprintf(stderr, "\n");
    for (const std::string& clave : orden_de_grupos) {
        const Orden* m = muestra[clave];
        const std::string rotulo = std::string(TC(m->grupo.clave, m->grupo.es)) + ": ";
        // Sangría colgante: los nombres que no caben siguen debajo del primero, alineados,
        // para que la línea siga leyéndose como una sola enumeración.
        const std::size_t sangria = rotulo.size();
        std::string linea = rotulo;
        bool primero = true;
        for (const std::string& nombre : porGrupo[clave]) {
            const std::string pieza = primero ? nombre : ", " + nombre;
            if (!primero && linea.size() + pieza.size() > static_cast<std::size_t>(ancho)) {
                std::fprintf(stderr, "%s,\n", linea.c_str());
                linea = std::string(sangria, ' ') + nombre;
            } else {
                linea += pieza;
            }
            primero = false;
        }
        std::fprintf(stderr, "%s\n", linea.c_str());
    }
    std::fprintf(stderr, "\n%s\n",
                 TC("t_todas_las__c1ee0e",
                    "«help <orden>» da el detalle de una: qué hace, sus opciones y ejemplos.\n"
                    "Todas admiten --on <url> (o --from, que es lo mismo) para actuar sobre\n"
                    "otro sitio sin moverse. Sin ella se usa el sitio actual. El tabulador\n"
                    "completa órdenes y URL. Basta con las primeras letras de una orden si\n"
                    "ninguna otra empieza igual; si varias lo hacen, se enumeran."));
    std::fprintf(stderr, "%s\n",
                 TC("t_ayuda_indice_patrones",
                    "«help patrones» explica los comodines: ls tank/*, destroy tank@auto-*…"));
    std::fprintf(stderr, "%s\n",
                 TC("t_ayuda_indice_urls",
                    "«help urls» explica cómo se nombra cada cosa, ficheros incluidos (+content, +path)."));
}


bool imprimeAyudaDe(const std::string& nombre, int ancho) {
    // No es una orden sino un TEMA: los comodines valen en muchas, y repetirlo en la ficha
    // de cada una sería tenerlo escrito veinte veces, que es como acaba desigual.
    const std::string tema = B::toLowerAscii(B::trim(nombre));
    if (tema == "urls" || tema == "url" || tema == "rutas" || tema == "paths") {
        std::fprintf(stderr, "\n%s\n\n",
                     TC("t_ayuda_urls",
                        "Cómo se nombra cada cosa\n"
                        "\n"
                        "  zfsm://                          la raíz: las conexiones\n"
                        "  zfsm://maq                       una máquina\n"
                        "  zfsm://maq/tank/datos            un pool o un dataset\n"
                        "  zfsm://maq/tank/datos@ayer       un snapshot\n"
                        "  zfsm://maq/tank/datos#marca      un bookmark\n"
                        "  zfsm://maq/tank/datos+content/a  un fichero o directorio DEL dataset\n"
                        "  zfsm://maq+path/var/log          cualquier ruta de la máquina\n"
                        "  zfsm://w11+path/C:/Users         en Windows, la unidad va primero\n"
                        "\n"
                        "Un bookmark solo tiene «+properties», y solo lo aceptan ls, info, create\n"
                        "(como origen de otro bookmark) y destroy; send lo toma en «--base #marca».\n"
                        "\n"
                        "+path cuelga de la máquina, nunca de un dataset: dentro de un dataset es\n"
                        "+content. Se entiende en TODAS las órdenes; lo que cambia es qué puede\n"
                        "hacer cada una con ella:\n"
                        "\n"
                        "  ls, cd, info, cp, rsync      la ruta es lo que manejan\n"
                        "  todir, fromdir, labelclear,  la ruta en vez de «/ruta» suelta; la URL\n"
                        "  import -d, discos de pool    dice además en qué máquina\n"
                        "  las de datasets y pools      SOLO si la ruta es exactamente el punto de\n"
                        "                               montaje (o .zfs/snapshot/<s>); se enseña\n"
                        "                               a qué equivale antes de actuar\n"
                        "\n"
                        "Estar DENTRO de un dataset no basta, y nunca se sube al que la contiene:\n"
                        "  destroy zfsm://m+path/mnt/tank/datos/fotos\n"
                        "  → no es un dataset; está dentro de tank/datos:\n"
                        "    zfsm://m/tank/datos+content/fotos\n"
                        "Para borrar ESE fichero o directorio: «destroy [-r] …+content/fotos».\n"
                        "\n"
                        "Dentro de +content o +path, «cd sub» y «cd ..» se mueven por directorios,\n"
                        "y el tabulador ofrece los nombres de cada uno.\n"
                        "\n"
                        "Un dataset SIN MONTAR se puede mirar igual: +content lo monta en solo\n"
                        "lectura en un temporal, sin cambiar su punto de montaje, y lo suelta al\n"
                        "salir de él. Para escribir no se monta nada: eso es «mount». No en Windows\n"
                        "ni en macOS, cuyo mount_zfs no respeta el solo lectura."));
        return true;
    }
    if (tema == "patrones" || tema == "patterns" || tema == "comodines" || tema == "wildcards") {
        std::fprintf(stderr, "\n%s\n\n",
                     TC("t_ayuda_patrones",
                        "Patrones en las URL\n"
                        "\n"
                        "  *        cualquier cosa dentro de un tramo (no cruza «/»)\n"
                        "  ?        un carácter\n"
                        "  [abc]    uno de esos; [a-z] un rango; [!x] cualquiera menos x\n"
                        "  {a,b*}   alternativas, cada una con sus comodines; admite espacios\n"
                        "\n"
                        "Valen en cualquier tramo: conexión, pool, dataset, @snapshot, #bookmark y\n"
                        "el detalle de +properties, +content y +path. Distinguen mayúsculas, como\n"
                        "ZFS.\n"
                        "Un comodín literal se escribe codificado: %2A es un «*» de verdad.\n"
                        "\n"
                        "En «ls», el último tramo FILTRA lo que se lista:\n"
                        "  ls tank/user/M*                  los hijos de tank/user que empiezan por M\n"
                        "  ls tank/data@auto-2024-*         solo esos snapshots\n"
                        "  ls tank+properties/{a*, b*}      las propiedades por a o por b\n"
                        "  ls zfsm://{nas,server}/*         los pools de las dos máquinas\n"
                        "\n"
                        "En las lecturas —get, info, status, history…— cada destino que casa se\n"
                        "atiende, y sus tablas se juntan en una con una columna DESTINO.\n"
                        "\n"
                        "En las que MODIFICAN —destroy, set, inherit, mount, unmount, hold,\n"
                        "release, scrub, install-daemon, install-package— el patrón solo puede\n"
                        "ir en el último tramo, se enseña SIEMPRE la lista exacta y se pide\n"
                        "confirmación salvo -y (en destroy, escribiendo cuántos son; con -n no\n"
                        "se pregunta). Con --check se ve la lista sin tocar nada:\n"
                        "  destroy tank/data@auto-2024-* --check\n"
                        "\n"
                        "Copiar, como en la shell: el ORIGEN puede casar con varios y el destino\n"
                        "solo con uno.\n"
                        "  cp tank+content/*.log server/tank       los .log, cada uno con su nombre\n"
                        "  cp /var/log/*.log tank                  también desde una ruta local\n"
                        "  rsync tank/copia --from tank+content/s* copia/s1, copia/s2…, como en rsync\n"
                        "Dos orígenes que llegarían con el mismo nombre se rechazan, y «*» no saca\n"
                        "los ficheros ocultos. Sin comodines, «+content/{a,b}» en rsync vuelca el\n"
                        "contenido de cada uno en el destino, como siempre.\n"
                        "\n"
                        "«cd», «send» y «diff» aceptan un patrón si casa con uno solo. Las\n"
                        "órdenes que actúan sobre uno por definición —rename, rollback, create,\n"
                        "clone…— lo rechazan.\n"
                        "Si nada coincide es un error, nunca se pasa el patrón tal cual."));
        return true;
    }
    const Orden* o = ordenPorNombre(nombre);
    if (!o) {
        return false;
    }
    std::fprintf(stderr, "\n");
    imprimeOrden(*o, ancho, true);
    std::fprintf(stderr, "\n");
    return true;
}

std::vector<std::string> nombresQueEmpiezanPor(const std::string& prefijo) {
    const std::string p = B::toLowerAscii(prefijo);
    std::vector<std::string> out;
    for (const Orden& o : kOrdenes) {
        if (B::startsWith(o.nombre, p)) {
            out.push_back(o.nombre);
        }
    }
    // «quit» no está en el catálogo —es sinónimo de exit— pero se completa igual.
    if (B::startsWith(std::string("quit"), p)) {
        out.push_back("quit");
    }
    return out;
}

std::vector<std::string> opcionesQueEmpiezanPor(const std::string& orden,
                                                const std::string& prefijo) {
    std::vector<std::string> out;
    const Orden* o = ordenPorNombre(orden);
    if (!o) {
        return out;
    }
    const auto anota = [&](const std::string& forma) {
        // De «--user <u> / --group <g>» salen dos opciones; de «-r», una.
        for (const std::string& trozo : B::split(forma, " ", true)) {
            if (trozo.size() >= 2 && trozo[0] == '-' && B::startsWith(trozo, prefijo)) {
                bool repetida = false;
                for (const auto& x : out) {
                    repetida = repetida || x == trozo;
                }
                if (!repetida) {
                    out.push_back(trozo);
                }
            }
        }
    };
    for (const Parametro& p : o->params) {
        anota(p.forma.es);
    }
    anota(o->uso.es);
    // `--on` y `--from` valen en todas.
    for (const char* comun : {"--on", "--from"}) {
        if (B::startsWith(std::string(comun), prefijo)) {
            bool repetida = false;
            for (const auto& x : out) {
                repetida = repetida || x == comun;
            }
            if (!repetida) {
                out.push_back(comun);
            }
        }
    }
    return out;
}

}  // namespace zfsmgr::cli
