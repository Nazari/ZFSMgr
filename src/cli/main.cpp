// zfsmgr-cli: la aplicación por línea de órdenes.
//
// Existe por dos motivos. El práctico: guiones, `cron` e integración continua, donde no
// hay sesión gráfica. Y el que importa aquí: **es la comprobación ejecutable de que la
// lógica está fuera de la interfaz**. Si el CLI puede hacer algo, esa parte ya no depende
// de Qt; si no puede, señala exactamente dónde sigue metida.
//
// Enlaza SOLO contra `zfsmgr_base`. No hay Qt en este binario, y ese es el contrato.
//
// Ver docs/diseno_tecnico_capa_base_sin_qt.md.

#include "agentversion.h"
#include "connectionjson.h"
#include "network_sync.h"
#include "presence.h"
#include "processes.h"
#include "daemoninstall.h"
#include "i18n.h"
#include "session.h"

#include "transporttunnel.h"
#include "transportcmd.h"
#include "transportrpc.h"
#include "helpers.h"
#include "shell.h"
#include "tabla.h"
#include "json.h"
#include "secretcipher.h"
#include "secretinput.h"
#include "sessionlock.h"
#include "storefiles.h"
#include "storewarnings.h"
#include "strutil.h"
#include "tr.h"
#include "zfsmurl.h"

#include <cstdio>
#include <cstdlib>
#include <ctime>

#ifdef _WIN32
#include <io.h>
#include <windows.h>
#endif
#include <algorithm>
#ifndef _WIN32
#include <sys/utsname.h>
#include <unistd.h>
#endif
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

namespace {

namespace B = zfsmgr::base;
using zfsmgr::cli::Formato;
using zfsmgr::cli::Tabla;
using zfsmgr::cli::Tipo;
namespace ST = zfsmgr::base::store;
namespace CJ = zfsmgr::base::connjson;

constexpr const char* kNombre = "zfsmgr-cli";

// A DÓNDE va la ayuda, que no es lo mismo según quién la pida.
//
// Iba siempre a la salida de error, así que `zfsmgr-cli --help | less` —o `| grep`, que es
// lo que uno hace con una ayuda de cuarenta líneas— no enseñaba NADA: el texto se había ido
// por el otro lado. La convención de toda la vida es que la ayuda PEDIDA es la salida
// normal del programa y va a stdout con estado 0, y que la que acompaña a un error va a
// stderr con estado distinto de 0, para que un guion pueda separar una cosa de la otra.
void uso(std::FILE* salida) {
    std::fprintf(salida,
                 TC("t_uso_s_opci_red",
                    "Uso: %s [opciones] <orden>\n"
                    "\n"
                    "Sin ninguna orden entra en MODO INTERACTIVO: un intérprete donde la\n"
                    "posición es una URL zfsm:// y todas las órdenes actúan sobre ella.\n"
                    "En un terminal es una SESIÓN, y solo hay una a la vez en cada máquina,\n"
                    "sea este intérprete o la interfaz gráfica.\n"
                    "\n"
                    "Órdenes:\n"
                    "  (ninguna)             Modo interactivo, empezando en la raíz (zfsm://)\n"
                    "  connections list      Lista las conexiones configuradas\n"
                    "  network seed          Hace de la configuración de este ordenador la de\n"
                    "                        toda la red, en los daemons de sus máquinas\n"
                    "  network join          Une este ordenador a la red que tienen sus daemons\n"
                    "                        (con la contraseña maestra de la red)\n"
                    "  url parse <zfsm://…>  Analiza una URL y enseña qué nombra\n"
                    "  version               Versión de esta herramienta\n"
                    "\n"
                    "Opciones:\n"
                    "  --password-fd <n>     Lee la contraseña maestra de ese descriptor.\n"
                    "                        Sin ella se pregunta por el terminal.\n"
                    "  --config-dir <ruta>   Directorio de configuración (por omisión,\n"
                    "                        ~/.config/ZFSMgr)\n"
                    "  --no-secrets          No descifra nada: no pide contraseña maestra.\n"
                    "                        Los campos cifrados salen como <cifrado>.\n"
                    "  --format text|tsv|json\n"
                    "                        text (por omisión) es para leer; tsv es para\n"
                    "                        guiones: sin encabezado, tabuladores, columnas\n"
                    "                        fijas en inglés y «-» donde no hay valor, igual\n"
                    "                        que `zfs list -H`; json es para programas: los\n"
                    "                        números salen como números, los booleanos como\n"
                    "                        booleanos y lo que no aplica como null.\n"
                    "                        connections list: id, name, type, os, user,\n"
                    "                        host, port, sudo, tls, connected\n"
                    "  --url <zfsm://…>      Dónde empezar en el modo interactivo\n"
                    "  --lang es|en          Idioma de los mensajes. Sin él, el que use la\n"
                    "                        interfaz gráfica (app.language de config.json).\n"
                    "  -v, --verbose         Cuenta por la salida de error lo que hace el\n"
                    "                        transporte con cada máquina\n"
                    "  -y, --yes             No preguntar antes de las acciones destructivas\n"
                    "  --no-schedule-check   No comprobar al arrancar el estado de las\n"
                    "                        programaciones de snapshots\n"
                    "  --no-tui              Terminal sencillo: sin línea multilínea, sin\n"
                    "                        repintar al cambiar el tamaño ni zona de estado\n"
                    "  --serve               Servicio para otro programa: una orden JSON por\n"
                    "                        línea en la entrada y eventos JSON en la salida\n"
                    "                        (la contraseña maestra, en la primera línea)\n"
                    "  -h, --help            Esta ayuda\n"
                    "\n"
                    "La contraseña maestra NO se pasa por argumento ni por variable de\n"
                    "entorno: las dos cosas quedan visibles en `ps` para cualquier usuario\n"
                    "de la máquina. Con el descriptor se puede usar cualquier gestor de\n"
                    "secretos:\n"
                    "\n"
                    "  %s --password-fd 3 connections list  3< <(pass show zfsmgr)\n"),
                 kNombre, kNombre);
}


// El directorio de configuración, que tiene que ser EL MISMO que usa la interfaz.
//
// `<home>/.config/ZFSMgr` en las cuatro plataformas, Windows incluido — que es lo que hace
// `ConnectionStore::configDir()`. Aquí se prefería `%APPDATA%\ZFSMgr` en Windows, que es
// lo idiomático allí pero NO es donde está el fichero: el CLI no veía ninguna conexión y
// arrancaba en la raíz aunque la interfaz tuviera media docena configuradas.
//
// El orden para averiguar el «home» imita al de `QDir::homePath()`, para que las dos
// mitades del programa no puedan discrepar: HOME, luego USERPROFILE, luego
// HOMEDRIVE+HOMEPATH.
std::string dirConfigPorOmision() {
    const char* home = std::getenv("HOME");
    if (home && *home) {
        return std::string(home) + "/.config/ZFSMgr";
    }
#ifdef _WIN32
    const char* perfil = std::getenv("USERPROFILE");
    if (perfil && *perfil) {
        return std::string(perfil) + "/.config/ZFSMgr";
    }
    const char* unidad = std::getenv("HOMEDRIVE");
    const char* ruta = std::getenv("HOMEPATH");
    if (unidad && *unidad && ruta && *ruta) {
        return std::string(unidad) + ruta + "/.config/ZFSMgr";
    }
#endif
    return ".config/ZFSMgr";
}

struct Opciones {
    int passwordFd{-1};
    std::string dirConfig;
    bool sinSecretos{false};
    Formato formato{Formato::Texto};
    std::string urlInicial;
    std::string idioma;
    bool verboso{false};
    bool asumirSi{false};
    bool sinComprobarProgramaciones{false};
    bool sinPantalla{false};
    bool servir{false};  // --serve: the shell as a service for another program
    // --data-key (with --serve): the first line is the DATA KEY another service already
    // opened, not the master password. The interface opens once —with a touch of the key or
    // the password— and hands the key to the service of each machine: a touch per service
    // otherwise.
    bool claveDeDatos{false};
    // The service's `ready` carries the data key, for the interface to hand on (above).
    bool anunciaClave{false};
    // --presence gui:<pid> (with --serve): this service announces the interface's session to
    // the daemons (presence.h). The interface passes it to its first service only.
    long long presenciaGui{0};
    // --session (with --serve): this service takes the machine's session lock as the
    // interface's, for an interface that cannot take it itself (the Java one). --take-session:
    // and if another session has it, it is closed first.
    bool tomaSesion{false};
    bool fuerzaSesion{false};
    std::vector<std::string> orden;
};


// La lista de conexiones. La tabla se construye en `session.cpp`, en el mismo sitio que la
// del `ls` de la raíz del intérprete: eran dos, con columnas distintas, y la misma pregunta
// se contestaba de dos maneras según por dónde se preguntara.
//
// De paso desaparece de aquí la lectura de config.json y del almacén de confianza, que
// también estaba duplicada — y con ella el fallo de mirar solo el primero, que hacía que
// una conexión CON TLS apareciera como si no lo tuviera.
int listarConexiones(const Opciones& op, const std::string& maestra) {
    const auto conns = zfsmgr::cli::cargarConexiones(op.dirConfig, maestra);
    if (!conns.aviso.empty()) {
        std::fprintf(stderr, "%s: %s\n", kNombre, conns.aviso.c_str());
        return 1;
    }
    if (conns.perfiles.empty()) {
        std::fprintf(stderr, TC("t_s_no_hay_c_8978da", "%s: no hay conexiones configuradas en %s\n"), kNombre, ST::configPath(op.dirConfig).c_str());
    }
    zfsmgr::cli::tablaDeConexiones(conns).imprime(op.formato);
    return 0;
}


// Las dos preguntas sobre la maestra —si hace falta y si abre— las contesta la capa base,
// que es donde las usa también la interfaz. Aquí solo se traduce el motivo.
//
// Antes esto miraba UN campo cifrado, el primero, con el argumento de que con Fernet basta
// para saber si la clave es la buena. Es cierto, pero deja pasar una configuración a MEDIO
// ROTAR —unos campos con la clave nueva y otros con la vieja—, que es exactamente lo que
// puede dejar una rotación interrumpida. Ahora se recorren todos.
bool hasSomethingEncrypted(const std::string& dirConfig) {
    return ST::hasSomethingEncrypted(dirConfig);
}

// Who holds the session, said for a person: «the interface of linarese (PID 1234, since
// 10:32)».
std::string quienTieneLaSesion(const B::session::Holder& h) {
    if (h.pid <= 0) {
        return T("t_ses_desconocida", "otra sesión, que todavía no ha dicho cuál es");
    }
    std::string desde = "?";
    if (h.since > 0) {
        const std::time_t t = static_cast<std::time_t>(h.since);
        const std::time_t ahora = std::time(nullptr);
        std::tm cuando{};
        std::tm hoy{};
#ifdef _WIN32
        localtime_s(&cuando, &t);
        localtime_s(&hoy, &ahora);
#else
        localtime_r(&t, &cuando);
        localtime_r(&ahora, &hoy);
#endif
        char buf[32];
        const bool mismoDia = cuando.tm_year == hoy.tm_year && cuando.tm_yday == hoy.tm_yday;
        std::strftime(buf, sizeof buf, mismoDia ? "%H:%M" : "%Y-%m-%d %H:%M", &cuando);
        desde = buf;
    }
    const std::string pid = std::to_string(h.pid);
    if (h.kind == "gui") {
        return B::format(T("t_ses_gui", "la interfaz gráfica de %1 (PID %2, desde %3)"),
                         {h.user, pid, desde});
    }
    return B::format(T("t_ses_cli", "el intérprete de zfsmgr-cli de %1 (PID %2, desde %3)"),
                     {h.user, pid, desde});
}

// One interactive session per machine (src/base/sessionlock.h). Held by `lock` until the
// program ends. False: another one is open and stays open, so this one does not start.
bool tomaLaSesion(B::session::Lock& lock) {
    for (int vuelta = 0; vuelta < 2; ++vuelta) {
        B::session::Holder h;
        std::string detalle;
        const auto r = lock.acquire("cli", h, detalle);
        if (r == B::session::Acquire::Held) {
            return true;
        }
        if (r == B::session::Acquire::Failed) {
            // Not a reason to refuse: only that two could be open at once, as before.
            std::fprintf(stderr,
                         TC("t_ses_sin_candado",
                            "%s: no se puede comprobar si ZFSMgr ya está abierto en esta "
                            "máquina (%s); se sigue igualmente\n"),
                         kNombre, detalle.c_str());
            return true;
        }
        std::fprintf(stderr, "%s: %s\n", kNombre,
                     B::format(T("t_ses_ocupada",
                                 "ZFSMgr ya está abierto en esta máquina: %1. Solo puede haber "
                                 "una sesión a la vez en cada máquina, sea la interfaz o este "
                                 "intérprete."),
                               {quienTieneLaSesion(h)})
                         .c_str());
        if (vuelta > 0 || h.pid <= 0) {
            return false;
        }
        // Closing it is offered —it may be a window forgotten somewhere, or hung—, never done
        // without asking.
        std::string resp;
        std::string err;
        if (!zfsmgr::cli::preguntarPorTerminal(
                T("t_ses_cerrarla", "¿Cerrar esa sesión y abrir esta? [s/N]: "), resp, err)) {
            return false;
        }
        const std::string a = B::toLowerAscii(B::trim(resp));
        if (!(a == "s" || a == "si" || a == "sí" || a == "y" || a == "yes")) {
            return false;
        }
        switch (B::session::stop(h, detalle)) {
            case B::session::Stop::Stopped:
                break;
            case B::session::Stop::NotAllowed:
                std::fprintf(
                    stderr, "%s: %s\n", kNombre,
                    B::format(T("t_ses_otro_usuario",
                                "es de %1, y solo esa persona o un administrador puede cerrarla: "
                                "desde su sesión, o con «sudo kill %2»"),
                              {h.user, std::to_string(h.pid)})
                        .c_str());
                return false;
            case B::session::Stop::StillRunning:
                std::fprintf(
                    stderr, "%s: %s\n", kNombre,
                    B::format(T("t_ses_sigue", "el proceso %1 no termina"), {std::to_string(h.pid)})
                        .c_str());
                return false;
            case B::session::Stop::Failed:
                std::fprintf(stderr, TC("t_ses_no_cierra", "%s: no se pudo cerrar: %s\n"), kNombre,
                             detalle.c_str());
                return false;
        }
    }
    return false;
}

// `--serve --session`: the lock taken for the interface, before its first line is read. Busy,
// it says who has it as an event —the interface offers to close it and starts the service
// again with --take-session— and the service ends. Nothing is asked here: there is no
// terminal, the interface asks.
bool tomaLaSesionDelServicio(B::session::Lock& lock, bool forzar) {
    namespace J = zfsmgr::base::json;
    B::session::Holder h;
    std::string detalle;
    auto r = lock.acquire("gui", h, detalle);
    if (r == B::session::Acquire::Busy && forzar && h.pid > 0) {
        const B::session::Stop parado = B::session::stop(h, detalle);
        if (parado != B::session::Stop::Stopped) {
            J::Value ev;
            ev.set("type", J::Value(std::string("error")));
            ev.set("code", J::Value(std::string("session_not_closed")));
            ev.set("text",
                   J::Value(
                       parado == B::session::Stop::NotAllowed
                           ? B::format(T("t_ses_otro_usuario",
                                         "es de %1, y solo esa persona o un administrador "
                                         "puede cerrarla: desde su sesión, o con «sudo "
                                         "kill %2»"),
                                       {h.user, std::to_string(h.pid)})
                       : parado == B::session::Stop::StillRunning
                           ? B::format(T("t_ses_sigue", "el proceso %1 no termina"),
                                       {std::to_string(h.pid)})
                           : B::format(T("t_ses_no_cierra2", "no se pudo cerrar: %1"), {detalle})));
            std::fputs((J::toCompact(ev) + "\n").c_str(), stdout);
            std::fflush(stdout);
            return false;
        }
        r = lock.acquire("gui", h, detalle);
    }
    if (r == B::session::Acquire::Held || r == B::session::Acquire::Failed) {
        // Failed: not a reason to refuse, as for the shell (only that two could be open).
        return true;
    }
    J::Value quien;
    quien.set("kind", J::Value(h.kind));
    quien.set("user", J::Value(h.user));
    quien.set("pid", J::Value(static_cast<double>(h.pid)));
    quien.set("since", J::Value(static_cast<double>(h.since)));
    J::Value ev;
    ev.set("type", J::Value(std::string("error")));
    ev.set("code", J::Value(std::string("session_busy")));
    ev.set("text", J::Value(B::format(T("t_ses_ocupada_gui",
                                        "ZFSMgr ya está abierto en esta máquina: %1. Solo puede "
                                        "haber una sesión a la vez en cada máquina."),
                                      {quienTieneLaSesion(h)})));
    ev.set("holder", quien);
    std::fputs((J::toCompact(ev) + "\n").c_str(), stdout);
    std::fflush(stdout);
    return false;
}

// One line of standard input, read byte by byte (see --serve). False at end of input.
bool leeLineaDeEntrada(std::string& linea) {
    linea.clear();
    char c = 0;
    while (true) {
#ifdef _WIN32
        const int n = _read(0, &c, 1);
#else
        const ssize_t n = ::read(0, &c, 1);
#endif
        if (n <= 0) {
            return !linea.empty();
        }
        if (c == '\n') {
            break;
        }
        linea.push_back(c);
    }
    if (!linea.empty() && linea.back() == '\r') {
        linea.pop_back();
    }
    return true;
}

}  // namespace

int main(int argc, char** argv) {
    // Antes que nada: escribir en un socket ya cerrado no puede matar el proceso.
    // Ver zfsmgr::base::ignoreSigpipeExceptInChildren.
    zfsmgr::base::ignoreSigpipeExceptInChildren();
    // La consola de Windows interpreta lo que le llega con la página de códigos OEM (850
    // en un Windows en español), y todo lo que escribe este programa es UTF-8: sin esto,
    // «— «help»» salía como «ÔÇö ┬½help┬½». Se ajustan las dos direcciones, porque por la
    // entrada llegan nombres de dataset con acentos.
    //
    // Si la salida está redirigida no hay consola y las llamadas fallan sin efecto, que es
    // lo correcto: a un fichero van los bytes UTF-8 tal cual.
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);
    SetConsoleCP(CP_UTF8);
#endif
    Opciones op;
    op.dirConfig = dirConfigPorOmision();
    // Los catálogos de traducción, donde estén: junto al ejecutable y en el árbol de
    // compilación. Se busca antes de leer nada para que hasta el mensaje de una opción
    // desconocida salga en el idioma que toque.
    zfsmgr::base::i18n::addSearchPath(zfsmgr::cli::dirDelEjecutable() + "/i18n");
    zfsmgr::base::i18n::addSearchPath(zfsmgr::cli::dirDelEjecutable() + "/../i18n");
    zfsmgr::base::i18n::addSearchPath(zfsmgr::cli::dirDelEjecutable() + "/../share/zfsmgr/i18n");
    zfsmgr::base::i18n::addSearchPath(zfsmgr::cli::dirDelEjecutable() + "/../Resources/i18n");

    // El IDIOMA, antes de imprimir nada.
    //
    // Se resolvía después del bucle de abajo, y ese bucle atiende `--help` RETORNANDO en el
    // acto: la ayuda salía siempre en castellano, con `--lang en` y con `app.language=en`
    // igual, aunque su texto lleva años traducido en `en.json`. Es lo primero que ve quien
    // no sabe usar la herramienta, así que era justo el peor sitio donde tenerlo.
    //
    // Va en una pasada aparte porque depende de dos opciones y una de ellas puede aparecer
    // DESPUÉS: `--config-dir` dice dónde está la preferencia de la interfaz gráfica, y
    // `--lang` la pisa. Leerlas aquí y volver a leerlas abajo no cuesta nada y evita tener
    // que reordenar el bucle o duplicar la impresión de la ayuda.
    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "--config-dir" && i + 1 < argc) {
            op.dirConfig = argv[++i];
        } else if (a == "--lang" && i + 1 < argc) {
            op.idioma = argv[++i];
        }
    }
    {
        std::string idioma = op.idioma;
        if (idioma.empty()) {
            ST::Warning aviso;
            const auto root = ST::readConfig(op.dirConfig, aviso);
            idioma = root["app"]["language"].toString();
            if (idioma.empty()) {
                idioma = root["ui"]["language"].toString();
            }
        }
        if (!idioma.empty()) {
            zfsmgr::base::i18n::setLanguage(idioma);
        }
    }

    for (int i = 1; i < argc; ++i) {
        const std::string a = argv[i];
        if (a == "-h" || a == "--help") {
            uso(stdout);
            return 0;
        }
        // `--version` and `-V`: what everybody types first. It answered «unknown option»
        // while the command `version` existed.
        if (a == "--version" || a == "-V") {
            op.orden = {"version"};
            break;
        }
        if (a == "--password-fd" && i + 1 < argc) {
            op.passwordFd = std::atoi(argv[++i]);
            continue;
        }
        if (a == "--config-dir" && i + 1 < argc) {
            op.dirConfig = argv[++i];
            continue;
        }
        if (a == "--no-secrets") {
            op.sinSecretos = true;
            continue;
        }
        if (a == "--lang" && i + 1 < argc) {
            op.idioma = argv[++i];
            continue;
        }
        if (a == "--url" && i + 1 < argc) {
            op.urlInicial = argv[++i];
            continue;
        }
        if (a == "-v" || a == "--verbose") {
            op.verboso = true;
            continue;
        }
        if (a == "-y" || a == "--yes") {
            op.asumirSi = true;
            continue;
        }
        if (a == "--serve") {
            op.servir = true;
            continue;
        }
        if (a == "--presence" && i + 1 < argc) {
            const std::string v = argv[++i];
            // «gui» alone: this service's own PID. What a daemon is asked to end on a forced
            // close (`sessions close --force`) must be zfsmgr-cli or the interface, never a
            // `java`: ending the service ends the Java interface, which lives on it.
            if (v == "gui") {
#ifdef _WIN32
                op.presenciaGui = static_cast<long long>(GetCurrentProcessId());
#else
                op.presenciaGui = static_cast<long long>(::getpid());
#endif
                continue;
            }
            if (v.rfind("gui:", 0) != 0 || v.size() < 5
                || v.find_first_not_of("0123456789", 4) != std::string::npos) {
                std::fprintf(stderr, TC("t_opcion_desconocida", "%s: opción desconocida: %s\n"),
                             kNombre, ("--presence " + v).c_str());
                return 2;
            }
            op.presenciaGui = std::atoll(v.c_str() + 4);
            continue;
        }
        if (a == "--session") {
            op.tomaSesion = true;
            continue;
        }
        if (a == "--take-session") {
            op.tomaSesion = true;
            op.fuerzaSesion = true;
            continue;
        }
        if (a == "--data-key") {
            op.claveDeDatos = true;
            continue;
        }
        if (a == "--no-tui") {
            op.sinPantalla = true;
            continue;
        }
        if (a == "--no-schedule-check") {
            op.sinComprobarProgramaciones = true;
            continue;
        }
        if (a == "--format" && i + 1 < argc) {
            const std::string v = argv[++i];
            if (v == "tsv") {
                op.formato = Formato::Tsv;
            } else if (v == "json") {
                op.formato = Formato::Json;
            } else if (v == "text") {
                op.formato = Formato::Texto;
            } else {
                std::fprintf(stderr, TC("t_s_formato__3b41bf", "%s: formato desconocido: %s (use text, tsv o json)\n"), kNombre, v.c_str());
                return 2;
            }
            continue;
        }
        // Una opción que no es de las globales es error SOLO antes de nombrar la orden.
        // Después pertenece a la orden, que la valida ella: `install-daemon-local --check`
        // tiene sus propias opciones, y tratarlas como globales las rechazaba sin llegar a
        // preguntarle. Las globales de arriba se siguen reconociendo en cualquier posición.
        if (!a.empty() && a[0] == '-' && op.orden.empty()) {
            std::fprintf(stderr, TC("t_opcion_desconocida", "%s: opción desconocida: %s\n"), kNombre, a.c_str());
            uso(stderr);
            return 2;
        }
        op.orden.push_back(a);
    }

    // Sin ninguna orden se entra en el intérprete, así que a partir de aquí NO se puede
    // indexar `op.orden` sin comprobar: quitar la guarda que había y dejar op.orden[0]
    // fue exactamente lo que hizo que el binario se cayera al arrancar sin argumentos.
    if (!op.orden.empty() && op.orden[0] == "version") {
#ifdef ZFSMGR_APP_VERSION
        // Con la huella entre paréntesis: `install-daemon` la lee del CLI de la otra máquina
        // para saber si es esta misma compilación, y el número de versión solo no lo dice.
        std::printf("%s %s (%s)\n", kNombre, ZFSMGR_APP_VERSION,
                    zfsmgr::base::agentversion::expected().c_str());
#else
        std::printf(TC("t_sin_version", "%s (sin versión)\n"), kNombre);
#endif
        return 0;
    }

    // `install-daemon-local`: el daemon de ESTA máquina, sin SSH ni configuración.
    //
    // La usan los instaladores del paquete, que corren en una máquina recién llegada donde
    // no hay conexiones ni contraseña maestra que pedir. Ejecuta el MISMO guion que
    // `install-daemon` manda por SSH —ver `daemoninstall::installLocal`—, así que no hay
    // una segunda copia de la lógica de systemd, launchd y rc.d que pueda divergir.
    if (!op.orden.empty() && (op.orden[0] == "install-daemon-local"
                              || op.orden[0] == "uninstall-daemon-local")) {
        const bool quitar = op.orden[0] == "uninstall-daemon-local";
        bool simular = false;
        bool comprobar = false;
        bool forzar = false;
        for (std::size_t i = 1; i < op.orden.size(); ++i) {
            // --check is a dry run, as in `install-daemon --check`; --check-jobs only asks the
            // running daemon for jobs in progress (the installers, before touching anything).
            if (op.orden[i] == "--check") {
                simular = true;
            } else if (op.orden[i] == "--check-jobs" && !quitar) {
                comprobar = true;
            } else if (op.orden[i] == "--force" && !quitar) {
                forzar = true;
            } else {
                std::fprintf(stderr,
                             TC("t_idl_uso4", "uso: %s %s [--check] [--check-jobs] [--force]\n"),
                             kNombre, op.orden[0].c_str());
                return 2;
            }
        }
#if defined(_WIN32)
        // Windows: the same task, firewall rule and TLS that `install-daemon` sets up over SSH.
        // No administrator check here: install-windows.ps1 elevates before calling this, and
        // without it schtasks /RU SYSTEM refuses and the error is shown.
        const std::string plataforma = "windows";
        const std::string arquitectura = "x86_64";
#else
#if defined(__APPLE__)
        const std::string plataforma = "macos";
#elif defined(__FreeBSD__)
        const std::string plataforma = "freebsd";
#else
        const std::string plataforma = "linux";
#endif
        struct utsname un {};
        const std::string arquitectura = uname(&un) == 0 ? std::string(un.machine) : "x86_64";
        if (!simular && geteuid() != 0) {
            std::fprintf(stderr, TC("t_idl_root2", "%s tiene que ejecutarse como root\n"),
                         op.orden[0].c_str());
            return 1;
        }
#endif
        namespace DI = zfsmgr::base::daemoninstall;
        if (quitar) {
            const DI::Result q = DI::uninstallLocal(plataforma, simular, [](const std::string& l) {
                std::printf("%s\n", l.c_str());
            });
            if (!q.ok()) {
                std::fprintf(stderr, "%s: %s\n", DI::labelOf(q.fallo).c_str(), q.detail.c_str());
                return 1;
            }
            return 0;
        }
        // **Con trabajos en curso no se reinstala**: reinstalar reinicia el servicio y lo que
        // estuviera copiando muere a medias. Se pregunta al daemon que está en marcha, con su
        // propio material TLS —esto corre como root—; si no hay daemon o no contesta, no hay
        // trabajos que proteger. `--check-jobs` solo hace esto: lo usa el instalador ANTES de
        // tocar nada, para no dejar un CLI nuevo con el daemon viejo a medio camino.
        if ((comprobar || !forzar) && !simular) {
            const auto lee = [](const std::string& ruta) {
                std::ifstream f(ruta, std::ios::binary);
                std::ostringstream ss;
                ss << f.rdbuf();
                return ss.str();
            };
            namespace TT = zfsmgr::base::transport;
            const TT::LocalAgentConfig cfg = TT::loadLocalAgentConfig();
            const std::string srv = lee(cfg.tlsCertPath);
            const std::string cli = lee(cfg.tlsClientCertPath);
            const std::string key = lee(cfg.tlsClientKeyPath);
            std::vector<std::string> enCurso;
            if (!srv.empty() && !cli.empty() && !key.empty()) {
                std::string out;
                std::string err;
                int rc = -1;
                if (TT::runLocalAgentRpc({"--job-list"}, srv, cli, key,
                                         cfg.port > 0 ? cfg.port : static_cast<std::uint16_t>(47653),
                                         5000, out, err, rc)
                    && rc == 0) {
                    enCurso = zfsmgr::base::helpers::activeJobIds(out);
                }
            }
            if (!enCurso.empty()) {
                std::fprintf(stderr,
                             TC("t_idl_trabajos",
                                "el daemon de esta máquina tiene %zu trabajos en curso, y "
                                "reinstalarlo los cortaría a medias:\n"),
                             enCurso.size());
                for (const std::string& id : enCurso) {
                    std::fprintf(stderr, "  %s\n", id.c_str());
                }
                if (!comprobar) {
                    std::fputs(TC("t_idl_trabajos_2",
                                  "Espere a que terminen, o repita con --force para cortarlos.\n"),
                               stderr);
                }
                return 3;
            }
            if (comprobar) {
                return 0;
            }
        }
        const std::string agente = zfsmgr::cli::rutaDelAgente(plataforma, arquitectura);
        if (agente.empty()) {
            std::fprintf(stderr,
                         TC("t_idl_sin_agente",
                            "no se encontró el agente de %s/%s junto a este ejecutable\n"),
                         plataforma.c_str(), arquitectura.c_str());
            return 1;
        }
        const DI::Result r = DI::installLocal(plataforma, agente, simular, [](const std::string& l) {
            std::printf("%s\n", l.c_str());
        });
        if (!r.ok()) {
            std::fprintf(stderr, "%s: %s\n", DI::labelOf(r.fallo).c_str(), r.detail.c_str());
            return 1;
        }
        if (!simular && r.isMac) {
            std::fputs(TC("t_idl_fda",
                          "En macOS falta un paso a mano: conceda «Acceso total al disco» a "
                          "/usr/local/libexec/zfsmgr-agent en Configuración del Sistema → "
                          "Privacidad y Seguridad, y reinicie el daemon.\n"),
                       stdout);
        }
        return 0;
    }

    if (op.orden.size() >= 3 && op.orden[0] == "url" && op.orden[1] == "parse") {
        zfsmgr::base::ZfsmUrl u;
        std::string err;
        if (!zfsmgr::base::parseZfsmUrl(op.orden[2], u, err)) {
            std::fprintf(stderr, TC("t_s_url_no_v_46bbde", "%s: URL no válida: %s\n"), kNombre, err.c_str());
            return 2;
        }
        // Los nombres de campo son parte de la interfaz pública: un guion que haga
        // `grep dataset` depende de ellos, así que van en inglés como la URL. El resto
        // de la salida del CLI sigue en el idioma de la aplicación.
        //
        // Aquí `text` y `tsv` son LA MISMA salida, y a propósito: siendo campo/valor, no
        // hay columnas que alinear ni encabezado que quitar, así que distinguirlos sería
        // dar a elegir entre dos cosas iguales.
        //
        // `json` sí es distinto, y por dos motivos concretos: `detail` es una LISTA —en
        // campo/valor sale como varias líneas con la misma clave, que es justo lo que un
        // guion no sabe leer— y `pool_root` es un booleano que aquí solo aparece cuando es
        // cierto, de modo que su ausencia significa «false» y hay que saberlo de antemano.
        const char* kind = "?";
        switch (u.kind) {
            case zfsmgr::base::ZfsmKind::Connection: kind = "connection"; break;
            case zfsmgr::base::ZfsmKind::Dataset: kind = "dataset"; break;
            case zfsmgr::base::ZfsmKind::Snapshot: kind = "snapshot"; break;
            case zfsmgr::base::ZfsmKind::Bookmark:
                kind = "bookmark";
                break;
            default: break;
        }
        if (op.formato == Formato::Json) {
            // En json las claves están TODAS, con `null` donde no hay valor: así
            // `.snapshot` siempre se puede leer y no hay que comprobar si la clave existe.
            const auto oNulo = [](const std::string& v) {
                return v.empty() ? B::json::Value() : B::json::Value(v);
            };
            B::json::Value o;
            o.set("kind", B::json::Value(kind));
            o.set("connection", oNulo(u.connection));
            o.set("pool", oNulo(u.pool));
            o.set("pool_root", B::json::Value(u.isPoolRoot()));
            o.set("dataset", oNulo(u.dataset));
            o.set("snapshot", oNulo(u.snapshot));
            o.set("bookmark", oNulo(u.bookmark));
            o.set("zfs_name", oNulo(u.zfsName()));
            o.set("section", oNulo(u.section));
            B::json::Value detalle;
            for (const std::string& d : u.detail) {
                detalle.push(B::json::Value(d));
            }
            // Vacío tiene que salir como `[]` y no como `null`: `detail` es una lista
            // siempre, y así se puede recorrer sin comprobar nada.
            if (u.detail.empty()) {
                detalle = B::json::Value(B::json::Array{});
            }
            o.set("detail", std::move(detalle));
            o.set("canonical", B::json::Value(zfsmgr::base::formatZfsmUrl(u)));
            std::printf("%s", B::json::toIndented(o).c_str());
            return 0;
        }
        std::printf("kind\t%s\n", kind);
        std::printf("connection\t%s\n", u.connection.c_str());
        if (!u.pool.empty()) std::printf("pool\t%s\n", u.pool.c_str());
        // Un pool ES un dataset en ZFS, así que no hay clase aparte: se dice si además
        // es la raíz de su pool.
        if (u.isPoolRoot()) std::printf("pool_root\ttrue\n");
        if (!u.dataset.empty()) std::printf("dataset\t%s\n", u.dataset.c_str());
        if (!u.snapshot.empty()) std::printf("snapshot\t%s\n", u.snapshot.c_str());
        if (!u.bookmark.empty())
            std::printf("bookmark\t%s\n", u.bookmark.c_str());
        if (!u.zfsName().empty()) std::printf("zfs_name\t%s\n", u.zfsName().c_str());
        if (!u.section.empty()) std::printf("section\t%s\n", u.section.c_str());
        for (const std::string& d : u.detail) std::printf("detail\t%s\n", d.c_str());
        // La forma canónica: es la que hay que guardar o comparar, no la tecleada.
        std::printf("canonical\t%s\n", zfsmgr::base::formatZfsmUrl(u).c_str());
        return 0;
    }

    // `network seed` / `network join`: on THIS computer's own configuration, not the network's.
    const bool ordenDeRed = op.orden.size() == 2 && op.orden[0] == "network"
                            && (op.orden[1] == "seed" || op.orden[1] == "join");
    if (!op.orden.empty() && !ordenDeRed
        && (op.orden.size() < 2 || op.orden[0] != "connections" || op.orden[1] != "list")) {
        std::fprintf(stderr, TC("t_s_orden_de_81e64c", "%s: orden desconocida\n"), kNombre);
        uso(stderr);
        return 2;
    }

    // The shell on a terminal is a SESSION, and there is one per machine: taken before the
    // master password is asked, so nobody types it to be told no. The `--serve` services, a
    // script feeding the shell through a pipe and `connections list` take nothing.
    // A computer in a network works on the network's materialisation (network_sync.h).
    if (!ordenDeRed && zfsmgr::cli::tieneRed(op.dirConfig)) {
        op.dirConfig = zfsmgr::cli::dirDeRed(op.dirConfig);
    }
    B::session::Lock sesion;
    if (!op.servir && op.orden.empty() && zfsmgr::cli::hayTerminal()) {
        if (!tomaLaSesion(sesion)) {
            return 1;
        }
#ifdef _WIN32
        zfsmgr::cli::setPresence("cli", static_cast<long long>(GetCurrentProcessId()));
#else
        zfsmgr::cli::setPresence("cli", static_cast<long long>(::getpid()));
#endif
    } else if (op.servir && op.presenciaGui > 0) {
        zfsmgr::cli::setPresence("gui", op.presenciaGui);
    }
    if (op.servir && op.tomaSesion && !tomaLaSesionDelServicio(sesion, op.fuerzaSesion)) {
        return 1;
    }

    // `maestra` ends up holding the DATA KEY, not the password: what is read here —the
    // service's first line, a descriptor, the terminal— is the master password, and
    // store::unlockWithPassword turns it into the key the secrets are under (migrating a
    // configuration from before, or creating the first master). The rest of the program
    // receives the key where it used to receive the password, and does not notice.
    std::string maestra;
    std::string contrasena;
    const auto abre = [&op, &contrasena, &maestra]() {
        ST::Warning aviso;
        const bool ok = ST::unlockWithPassword(op.dirConfig, contrasena, maestra, aviso);
        if (!ok && aviso.reason != ST::Reason::CannotDecrypt
            && aviso.reason != ST::Reason::MasterPasswordRequired) {
            // Not «wrong password»: the file could not be read or written. Said as it is.
            std::fprintf(stderr, "%s: %s\n", kNombre, ST::labelOf(aviso).c_str());
        }
        return ok;
    };
    // Si se da un descriptor, se lee SIEMPRE, aunque todavía no haya nada cifrado. Antes
    // solo se leía cuando ya lo había, y eso es un pez que se muerde la cola: para dar de
    // alta la PRIMERA conexión con contraseña hace falta una maestra, y no se pedía porque
    // aún no había nada que descifrar.
    if (!op.sinSecretos
        && (op.passwordFd >= 0 || op.servir || hasSomethingEncrypted(op.dirConfig))) {
        std::string err;
        if (op.servir && op.passwordFd < 0 && op.claveDeDatos) {
            // The data key another service opened. Checked like a master always was.
            ST::Warning aviso;
            const bool leida = leeLineaDeEntrada(maestra) || maestra.empty();
            if (!leida
                || (hasSomethingEncrypted(op.dirConfig)
                    && !ST::masterOpensEverything(op.dirConfig, maestra, aviso))) {
                std::fputs("{\"type\":\"error\",\"text\":\"wrong data key\"}\n", stdout);
                return 1;
            }
        } else if (op.servir && op.passwordFd < 0) {
            // The service's first line of input. Read byte by byte: a buffered read would
            // swallow the requests the client may already have written behind it.
            // The first line is the master password, empty when nothing is encrypted —or
            // when there are keys registered: then the service stays LOCKED, waiting for a
            // touch or a password (zfsmgr::cli::servicioCerrado).
            const bool leida = leeLineaDeEntrada(contrasena) || contrasena.empty();
            if (leida && contrasena.empty() && ST::hasMasterSlots(op.dirConfig)
                && !ST::keySlots(op.dirConfig).empty()) {
                if (!zfsmgr::cli::servicioCerrado(op.dirConfig, maestra)) {
                    return 1;
                }
            } else if (!leida || !abre()) {
                std::fputs("{\"type\":\"error\",\"text\":\"wrong master password\"}\n", stdout);
                return 1;
            }
            op.anunciaClave = true;
        } else if (op.passwordFd >= 0) {
            if (!zfsmgr::cli::leerSecretoDeDescriptor(op.passwordFd, contrasena, err)) {
                std::fprintf(stderr, "%s: %s\n", kNombre, err.c_str());
                return 1;
            }
            // Por descriptor no se puede volver a preguntar —ya se leyó—, así que se
            // termina con error en vez de seguir con secretos que no abren. Un guion se
            // entera por el código de salida, que es como se entera un guion de todo.
            if (!abre()) {
                std::fputs(TC("t_maestra_no_abre", "contraseña maestra incorrecta: no abre los "
                             "secretos guardados\n"), stderr);
                return 1;
            }
        } else {
            // Con terminal se vuelve a preguntar, como hace la interfaz gráfica. Tres
            // intentos: los suficientes para un dedazo, no tantos como para que esto sirva
            // de banco de pruebas a nadie.
            bool abierta = false;
            // A registered key connected: touching it opens, and what is typed meanwhile is
            // the password, as a first try.
            std::string tecleada;
            if (ST::hasMasterSlots(op.dirConfig)
                && zfsmgr::cli::abrirConLlave(op.dirConfig, maestra, tecleada)) {
                abierta = true;
            } else if (!tecleada.empty()) {
                contrasena = tecleada;
                abierta = abre();
                if (!abierta) {
                    std::fputs(TC("t_maestra_no_abre",
                                  "contraseña maestra incorrecta: no abre los "
                                  "secretos guardados\n"),
                               stderr);
                }
            }
            for (int intento = 0; intento < 3 && !abierta; ++intento) {
                if (!zfsmgr::cli::preguntarSecretoPorTerminal(
                        T("t_p_maestra", "Contraseña maestra: "), contrasena, err)) {
                    std::fprintf(stderr, "%s: %s\n", kNombre, err.c_str());
                    return 1;
                }
                abierta = abre();
                if (!abierta) {
                    std::fputs(TC("t_maestra_no_abre", "contraseña maestra incorrecta: no abre los "
                                 "secretos guardados\n"), stderr);
                }
            }
            if (!abierta) {
                return 1;
            }
        }
    }
    if (ordenDeRed) {
        // join opens the network with the master password just typed: it must be the
        // network's (the one of the computer that seeded it).
        const int r = op.orden[1] == "seed"
                          ? zfsmgr::cli::sembrarRed(op.dirConfig, maestra)
                          : zfsmgr::cli::unirseARed(op.dirConfig, maestra, contrasena);
        if (!contrasena.empty()) {
            volatile char* q2 = &contrasena[0];
            for (std::size_t i = 0; i < contrasena.size(); ++i) {
                q2[i] = '\0';
            }
        }
        return r;
    }
    if (!contrasena.empty()) {
        volatile char* q = &contrasena[0];
        for (std::size_t i = 0; i < contrasena.size(); ++i) {
            q[i] = '\0';
        }
    }

    int rc = 0;
    if (op.servir) {
        auto ses = zfsmgr::cli::crearSesionDeFondo(op.dirConfig, maestra);
        rc = zfsmgr::cli::servirOrdenes(*ses, op.anunciaClave);
        zfsmgr::base::transport::closeAllTunnels(ses->transporte);
    } else if (op.orden.empty()) {
        // Sin orden, el intérprete. Es la puerta por la que el CLI pasa de leer la
        // configuración a hablar con las máquinas.
        auto ses = zfsmgr::cli::crearSesion(op.dirConfig, maestra, op.verboso, op.sinSecretos);
        rc = zfsmgr::cli::ejecutarShell(*ses, op.formato, op.urlInicial, op.asumirSi,
                                        !op.sinComprobarProgramaciones, !op.sinPantalla);
        zfsmgr::base::transport::closeAllTunnels(ses->transporte);
    } else {
        rc = listarConexiones(op, maestra);
    }
    // El secreto no se queda en memoria más de lo necesario.
    //
    // Y los túneles tampoco se quedan vivos: un `ssh -L` lleva `setsid()` —para que el
    // Ctrl-C del terminal no se lo lleve por delante— y eso hace que sobreviva al
    // intérprete que lo montó. Cada ejecución dejaba uno atrás, reteniendo un puerto.
    if (!maestra.empty()) {
        volatile char* p = &maestra[0];
        for (std::size_t i = 0; i < maestra.size(); ++i) {
            p[i] = '\0';
        }
    }
    return rc;
}
