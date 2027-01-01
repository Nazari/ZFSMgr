// Test de la capa base. SIN Qt: este ejecutable se enlaza solo contra zfsmgr_base, y
// esa es justamente la comprobación que aporta. Por eso no usa QTest y trae su propio
// arnés de cuatro líneas.

#include "zfsprops.h"
#include "daemoninstall.h"
#include "syncing.h"
#include "osinfo.h"
#include "peers.h"
#include "advanced.h"
#include "requests.h"
#include "pools.h"
#include "snapshots.h"
#include "datasets.h"
#include "transfer.h"
#include "zfsallow.h"
#include "daemonpayload.h"
#include "connectionjson.h"
#include "listings.h"
#include "storefiles.h"
#include "sessionlock.h"
#include "sessions.h"
#include "storewarnings.h"
#include "connectionprofile.h"
#include "copyspec.h"
#include "compresion.h"
#include "helpers.h"
#ifndef _WIN32
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <fcntl.h>
#include <unistd.h>
#endif
#include <iterator>
#include <cerrno>
#include <csignal>
#include "json.h"
#include "processes.h"
#include "refreshparse.h"
#include "agentversion.h"
#include "connectionjson.h"
#include "listings.h"
#include "secretcipher.h"
#include "network.h"
#include "strutil.h"
#include "tlsclient.h"
#include "tlsserver.h"
#include "transportcmd.h"
#include "transportsession.h"
#include "transportrpc.h"
#include "transportsession.h"
#include "transporttunnel.h"
#include "zfsmurl.h"
#include "gsa.h"
#include "agentmsg.h"
#include "i18n.h"
#include "zfsprops.h"
#include <algorithm>
#include <sstream>
#include <atomic>

#include <chrono>
#include <thread>
#ifndef _WIN32
#include <arpa/inet.h>
#include <netinet/in.h>
#include <openssl/ssl.h>
#include <signal.h>
#include <sys/socket.h>
#include <unistd.h>
#endif
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace {

int fallos = 0;
int pasados = 0;
// El caso que se está corriendo, para decir en cuál falla cada comprobación.
const char* g_casoActual = "";

void comprobar(bool ok, const std::string& nombre, const std::string& detalle = {}) {
    if (ok) {
        ++pasados;
        return;
    }
    ++fallos;

    std::fprintf(stderr, "FALLO [%s]: %s\n", g_casoActual, nombre.c_str());
    if (!detalle.empty()) {
        std::fprintf(stderr, "       %s\n", detalle.c_str());
    }
}

void igual(const std::string& obtenido, const std::string& esperado, const std::string& nombre) {
    comprobar(obtenido == esperado, nombre,
              "obtenido [" + obtenido + "] esperado [" + esperado + "]");
}

using namespace zfsmgr::base;
// Los alias que el antiguo main() declaraba arriba y usaban varios casos.
namespace H = zfsmgr::base::helpers;
namespace dp = zfsmgr::base::daemonpayload;

void caso01() {
    // --- trim
    igual(trim("  a b  "), "a b", "trim quita por los dos lados");
    igual(trim("\t\n x \r\n"), "x", "trim cuenta tabuladores y saltos");
    igual(trim("   "), "", "trim de solo espacios da vacio");
    igual(trim(""), "", "trim de vacio no revienta");
}

void caso02() {
    // --- replaceAll
    {
        std::string s = "a.b.c";
        replaceAll(s, ".", "-");
        igual(s, "a-b-c", "replaceAll sustituye todas");
    }
    {
        // El caso que cuelga si se avanza mal: lo insertado contiene lo buscado.
        std::string s = "xx";
        replaceAll(s, "x", "xy");
        igual(s, "xyxy", "replaceAll no se repite sobre lo insertado");
    }
    {
        std::string s = "abc";
        replaceAll(s, "", "z");
        igual(s, "abc", "replaceAll con patron vacio no hace nada");
    }
}

void caso03() {
    // --- format: la semantica que importa es UNA sola pasada
    igual(format("%1-%2", {"a", "b"}), "a-b", "format sustituye posicionalmente");
    igual(format("%2-%1", {"a", "b"}), "b-a", "format respeta el orden pedido");
    // Comprobado contra QString::arg(): un argumento que contiene %1 NO se re-sustituye.
    igual(format("A=%1 B=%2", {"%2", "z"}), "A=%2 B=z",
          "format no vuelve a mirar dentro de lo insertado");
    // Con trece argumentos conviven %1 y %10: hay que leer el numero mas largo.
    {
        std::vector<std::string> args;
        for (int i = 1; i <= 13; ++i) {
            args.push_back("<" + std::to_string(i) + ">");
        }
        igual(format("%1|%10|%13", args), "<1>|<10>|<13>", "format lee numeros de dos cifras");
    }
    igual(format("%9", {"a"}), "%9", "format deja literal lo que se sale de rango");
    igual(format("100%", {}), "100%", "format tolera un porcentaje suelto al final");
    igual(format("50%x", {"a"}), "50%x", "format tolera un porcentaje sin numero");
}

void caso04() {
    // --- shSingleQuote
    igual(shSingleQuote("simple"), "'simple'", "shSingleQuote envuelve");
    igual(shSingleQuote("a'b"), "'a'\"'\"'b'", "shSingleQuote escapa la comilla simple");
    igual(shSingleQuote(""), "''", "shSingleQuote de vacio da dos comillas");
}

void caso05() {
    // --- daemonpayload: rutas fijas, que son contrato con el agente instalado
    namespace dp = zfsmgr::base::daemonpayload;
    igual(dp::unixBinPath(), "/usr/local/libexec/zfsmgr-agent", "ruta del binario Unix");
    igual(dp::tlsClientKeyPath(), "/etc/zfsmgr/tls/client.key", "ruta de la clave de cliente");
    igual(dp::windowsBinPath(), "C:\\ProgramData\\ZFSMgr\\agent\\zfsmgr-agent.exe",
          "ruta del binario de Windows");

    // Y la configuracion cita para el shell, que es lo que impide que una version con
    // comilla se coma el resto del fichero.
    {
        const std::string s = dp::simpleConfigPayload("v'q", "v3");
        comprobar(s.find("VERSION='v'\"'\"'q'\n") != std::string::npos,
                  "simpleConfigPayload cita la comilla simple");
        comprobar(s.find("TLS_CLIENT_KEY='/etc/zfsmgr/tls/client.key'\n") != std::string::npos,
                  "simpleConfigPayload llega hasta el ultimo campo");
    }
}

void caso06() {
    // --- recortes por CARACTER, no por byte
    // El caso que lo destapo comparando contra Qt: cortar "aE" acentuado por bytes deja
    // UTF-8 invalido, y left() es lo que recorta las lineas del registro.
    {
        const std::string ae = "\xc3\xa1\xc3\x89";  // "áÉ" en UTF-8, 2 caracteres, 4 bytes
        igual(left(ae, 1), "\xc3\xa1", "left corta por caracteres, no por bytes");
        igual(left(ae, 3), ae, "left mas alla del final devuelve todo");
        igual(mid(ae, 1), "\xc3\x89", "mid cuenta caracteres");
        igual(mid(ae, 2), "", "mid en el final da vacio");
        igual(mid(ae, 5), "", "mid pasado el final no revienta");
        igual(mid("abcdef", 1, 3), "bcd", "mid con longitud");
        comprobar(byteOfChar(ae, 1) == 2, "byteOfChar salta el byte de continuacion");
    }
}

void caso07() {
    // --- caja ASCII, y SOLO ASCII: es una divergencia buscada respecto a Qt
    igual(toLowerAscii("ABC"), "abc", "toLowerAscii en ASCII");
    igual(toUpperAscii("abc"), "ABC", "toUpperAscii en ASCII");
    igual(toLowerAscii("\xc3\x89"), "\xc3\x89", "toLowerAscii NO toca los acentos (a proposito)");
}

void caso08() {
    // --- contains / startsWith / endsWith / indexOf
    comprobar(contains("abc", "b"), "contains encuentra");
    comprobar(!contains("abc", "z"), "contains no inventa");
    comprobar(startsWith("abc", "ab"), "startsWith");
    comprobar(!startsWith("a", "ab"), "startsWith no se sale del final");
    comprobar(endsWith("abc", "bc"), "endsWith");
    comprobar(indexOf("abc", "z") == -1, "indexOf devuelve -1 si no hay");
    comprobar(indexOf("abcb", "b") == 1, "indexOf da la primera");
    comprobar(lastIndexOf("abcb", "b") == 3, "lastIndexOf da la ultima");
}

void caso09() {
    // --- simplify: colapsa y recorta, como QString::simplified()
    igual(simplify("  a  b  "), "a b", "simplify colapsa y recorta");
    igual(simplify("a\tb\nc"), "a b c", "simplify trata tabuladores y saltos");
    igual(simplify("   "), "", "simplify de solo espacios da vacio");
}

void caso10() {
    // --- split / join
    igual(join(split("//a//b//", "/", true), "|"), "a|b", "split saltando vacios");
    igual(join(split("a/b", "/", false), "|"), "a|b", "split conservando vacios");
    igual(join(split("", "/", false), "|"), "", "split de vacio da un trozo vacio");
    igual(join({"a", "b"}, "-"), "a-b", "join");
    igual(join({}, "-"), "", "join de nada da vacio");
}

void caso11() {
    // --- helpers portados a mano desde mwhelpers
    namespace H = zfsmgr::base::helpers;
    igual(H::parentDatasetName("pool/a/b"), "pool/a", "parentDatasetName sube un nivel");
    igual(H::parentDatasetName("pool"), "", "la raiz del pool no tiene padre");
    igual(H::parentDatasetName("/x"), "", "una barra al principio no cuenta como padre");
    comprobar(H::isMountedValueTrue(" YES "), "isMountedValueTrue recorta y no distingue caja");
    comprobar(!H::isMountedValueTrue("no"), "isMountedValueTrue rechaza el no");
    comprobar(H::isWindowsOsType("Microsoft Windows 11"), "isWindowsOsType reconoce");
    comprobar(!H::parentMountCheckRequired("none", "on"), "un padre en none no exige montaje");
    comprobar(!H::parentMountCheckRequired("/m", "off"), "canmount=off no exige montaje");
    comprobar(H::parentAllowsChildMount("none", "on", "no"), "si no se exige, se permite");
    comprobar(!H::parentAllowsChildMount("/m", "on", "no"), "padre exigido y sin montar: no");

    // El apostrofo es lo que rompe una orden si se cuela sin citar.
    igual(H::buildSingleMountCommand("po'ol/ds"), "zfs mount 'po'\"'\"'ol/ds'",
          "buildSingleMountCommand cita el apostrofo");

    {
        // «¿Hay descendientes montados?» ya no es un guion por plataforma ejecutado por SSH:
        // se contesta con la lista que da `--dump-zfs-mount`.
        namespace L2 = zfsmgr::base::listings;
        const std::string j =
            R"({"datasets":{"tank/datos":{"mountpoint":"/tank/datos"},)"
            R"("tank/datos/hijo":{"mountpoint":"/tank/datos/hijo"},)"
            R"("tank/datos2":{"mountpoint":"/tank/datos2"}}})";
        comprobar(L2::hasMountedDescendants(j, "tank/datos"),
                  "montados: un hijo montado cuenta");
        // **«tank/datos2» empieza por «tank/datos» y NO está debajo de él.** Sin la barra en
        // el prefijo, desmontar «tank/datos» preguntaría por un dataset hermano.
        comprobar(!L2::hasMountedDescendants(j, "tank/datos2"),
                  "montados: un hermano con nombre parecido no cuenta");
        // El propio dataset tampoco: la pregunta es si desmontarlo arrastra a otros.
        comprobar(!L2::hasMountedDescendants(
                      R"({"datasets":{"tank/solo":{"mountpoint":"/tank/solo"}}})", "tank/solo"),
                  "montados: uno mismo no es descendiente de sí mismo");
        comprobar(!L2::hasMountedDescendants(R"({"datasets":{}})", "tank/datos"),
                  "montados: ninguno montado no es un error");
    }

    igual(H::streamCodecName(H::StreamCodec::Zstd), "zstd-fast", "nombre del codec zstd");
    comprobar(H::chooseStreamCodec(true, true) == H::StreamCodec::Zstd, "zstd gana a gzip");
    comprobar(H::chooseStreamCodec(false, true) == H::StreamCodec::Gzip, "gzip si no hay zstd");
    comprobar(H::chooseStreamCodec(false, false) == H::StreamCodec::None, "sin codec si no hay ninguno");
    // El destino Unix repite %1 dos veces: si format solo sustituyera la primera, el
    // tar acabaria extrayendo en el directorio equivocado.
    comprobar(contains(H::buildTarDestinationCommand(false, "/m", H::StreamCodec::None),
                       "mkdir -p '/m' && tar --acls --xattrs -xpf - -C '/m'"),
              "buildTarDestinationCommand sustituye las DOS apariciones de %1");

    igual(H::stripToJson("basura {\"a\":1}"), "{\"a\":1}", "stripToJson descarta lo previo");
    igual(H::stripToJson("sin llave"), "sin llave", "stripToJson devuelve tal cual si no hay");
    igual(H::oneLine("  a   b  ", 220), "a b", "oneLine colapsa espacios");
    igual(H::oneLine("\xc3\xa1\xc3\x89", 1), "\xc3\xa1", "oneLine recorta por caracteres");
}

void caso12() {
    // --- lo que se apoya en ConnectionProfile
    {
        zfsmgr::base::ConnectionProfile p;
        p.username = "linarese";
        p.host = "unib.local";
        igual(H::sshUserHost(p), "linarese@unib.local", "sshUserHost");
        igual(H::sshUserHostPort(p), "linarese@unib.local:22", "sin puerto se asume el 22");
        p.port = 2222;
        igual(H::sshUserHostPort(p), "linarese@unib.local:2222", "con puerto explicito");
        igual(H::sshAddressFamilyOption(p), "", "sin familia no se pasa opcion");
        p.sshAddressFamily = " IPv6 ";
        igual(H::sshAddressFamilyOption(p), "-6", "la familia se recorta y no distingue caja");
        p.sshAddressFamily = "raro";
        igual(H::sshAddressFamilyOption(p), "", "una familia desconocida no inventa opcion");

        // scp usa -P mayuscula, no -p. Confundirlas es un fallo silencioso: -p conserva
        // marcas de tiempo y el puerto se va al 22.
        p.sshAddressFamily.clear();
        const auto args = H::scpUploadArgs(p, "/l/a b", "/r/c", false);
        bool tieneMayus = false;
        for (const auto& a : args) {
            if (a == "-P") { tieneMayus = true; }
            comprobar(a != "-p", "scpUploadArgs NO usa -p minuscula");
        }
        comprobar(tieneMayus, "scpUploadArgs usa -P mayuscula para el puerto");
        comprobar(args.back() == "linarese@unib.local:/r/c", "el destino va al final");
        // Sin multiplexado no debe aparecer ControlPath.
        for (const auto& a : args) {
            comprobar(!contains(a, "ControlPath"), "sin multiplexado no hay ControlPath");
        }

        // sudo: without a password, -n; with one, the password is NOT in the command in any
        // form, and goes as the first line of stdin, before whatever the command reads.
        p.osType = "linux";
        p.useSudo = true;
        comprobar(contains(H::withSudoCommand(p, "zfs list"), "sudo -n sh -c"),
                  "sin contrasena se usa sudo -n");
        igual(H::sudoStdin(p, H::withSudoCommand(p, "zfs list"), "x"), "x",
              "sin contrasena la entrada no cambia");
        p.password = "rpq231";
        const std::string conPw = H::withSudoCommand(p, "zfs list");
        comprobar(!contains(conPw, "rpq231"), "la contrasena NO aparece en claro");
        comprobar(!contains(conPw, H::shPrintfOctalEscaped("rpq231")), "ni escapada en octal");
        comprobar(H::readsSudoPasswordFromStdin(conPw), "la orden la lee de la entrada");
        igual(H::sudoStdin(p, conPw, std::string()), "rpq231\n", "la contrasena, sola");
        igual(H::sudoStdin(p, conPw, "BIN"), "rpq231\nBIN", "la contrasena, y detras los datos");
        igual(H::sudoStdin(p, "zfs list", "BIN"), "BIN", "una orden sin sudo no la recibe");
        {
            // Both ends of a pipeline: both passwords in the pipeline's stdin, none in it.
            zfsmgr::base::ConnectionProfile otro = p;
            otro.password = "otraClave";
            std::string entrada;
            const std::string t = H::sudoPipeline(
                p, "ssh a " + zfsmgr::base::shSingleQuote(H::withSudoCommand(p, "tar c")), otro,
                H::withSudoCommand(otro, "recv"), entrada);
            igual(entrada, "rpq231\notraClave\n", "las dos contrasenas, en orden");
            comprobar(!contains(t, "rpq231") && !contains(t, "otraClave"), "ninguna en la tuberia");
            // And it really runs: each end gets ITS password as its first line, and the
            // receiving end gets the sender's output after it. The ends stand in for sudo
            // by reading one line, as sudo -S does.
            const std::string falsa =
                H::sudoPipeline(p, "sh -c 'IFS= read -r x; echo \"S:$x\"'", otro,
                                "sh -c 'IFS= read -r x; echo \"D:$x\"; cat'", entrada);
            const auto r = zfsmgr::base::runExecStream("sh", {"-c", falsa}, entrada, 10000, {});
            igual(r.out, "D:otraClave\nS:rpq231\n", "cada punta recibe su contrasena");
        }
        // En Windows no hay sudo: la orden sale intacta.
        p.osType = "Windows 11";
        igual(H::withSudoCommand(p, "zfs list"), "zfs list", "en Windows no se envuelve en sudo");
        // Y el agente se invoca con el operador de llamada de PowerShell.
        comprobar(startsWith(H::agentCommand(p, "--health"), "& \""),
                  "en Windows el agente lleva el operador &");
    }

    igual(H::shPrintfOctalEscaped("A"), "\\0101", "escapado octal de un ASCII");
    igual(H::shPrintfOctalEscaped(""), "", "escapado octal de vacio");
    // Un caracter multibyte sale como VARIOS escapes, uno por byte.
    igual(H::shPrintfOctalEscaped("\xc3\xb1"), "\\0303\\0261", "escapado octal byte a byte");
    comprobar(contains(H::sshControlPath(), "%C"), "sshControlPath lleva el marcador %C");
}

void caso13() {
    // --- caja UTF-8: el caso que obligo a implementarla
    // Con toLowerAscii esto devolvia false y un rechazo de contrasena se habria
    // clasificado como «no se pudo comprobar», sin avisar al usuario.
    comprobar(H::looksLikeSudoAuthFailure("SUDO: 1 INTENTO DE CONTRASE\xc3\x91""A INCORRECTO"),
              "detecta el rechazo aunque venga en mayusculas CON acento");
    comprobar(H::looksLikeSudoAuthFailure("FALLO DE AUTENTICACI\xc3\x93N"),
              "detecta el fallo de autenticacion en mayusculas");
    comprobar(H::looksLikeSudoAuthFailure("Sorry, try again."), "detecta el mensaje en ingles");
    // Autorizacion, NO autenticacion: volver a teclear la clave no arregla nada.
    comprobar(!H::looksLikeSudoAuthFailure("user is not in the sudoers file"),
              "no confunde sudoers con contrasena mala");
    comprobar(!H::looksLikeSudoAuthFailure("EL USUARIO NO EST\xc3\x81 EN EL FICHERO SUDOERS"),
              "tampoco en mayusculas con acento");
    comprobar(!H::looksLikeSudoAuthFailure(""), "el vacio no es un fallo");
    igual(toLowerUtf8("CONTRASE\xc3\x91""A"), "contrase\xc3\xb1""a", "toLowerUtf8 baja la enye");
    igual(toUpperUtf8("ni\xc3\xb1o"), "NI\xc3\x91O", "toUpperUtf8 sube la enye");
}

void caso14() {
    // --- secretos: lo que NUNCA debe acabar en disco
    {
        std::vector<H::StorableSecret> ss{{"k1", "rpq231"}};
        bool ok = false;
        const std::string red = H::redactSecretsForStorage("echo rpq231 | sudo -S x", ss, &ok);
        comprobar(ok, "redactSecretsForStorage dice que pudo");
        comprobar(!contains(red, "rpq231"), "el secreto NO queda en el texto guardado");
        comprobar(contains(red, H::storedSecretMarkerPrefix()), "queda el marcador");
        igual(H::restoreSecretsFromStorage(red, ss),
              "echo " + H::shPrintfOctalEscaped("rpq231") + " | sudo -S x",
              "restoreSecretsFromStorage devuelve la forma octal");
        // Y la forma octal tambien se tapa, que es la que produce withSudoCommand.
        bool ok2 = false;
        const std::string red2 = H::redactSecretsForStorage(H::shPrintfOctalEscaped("rpq231"), ss, &ok2);
        comprobar(ok2 && !contains(red2, H::shPrintfOctalEscaped("rpq231")),
                  "tambien tapa el secreto escapado en octal");
    }
}

void caso15() {
    // --- letras de unidad
    igual(H::normalizeDriveLetterValue("Z:\\"), "Z", "normaliza Z:\\");
    igual(H::normalizeDriveLetterValue(" y: "), "Y", "recorta y sube la caja");
    igual(H::normalizeDriveLetterValue("none"), "", "none no es letra");
    igual(H::normalizeDriveLetterValue("12"), "", "un digito no es letra");
    igual(H::normalizeDriveLetterValue(""), "", "el vacio no es letra");
}

void caso16() {
    // --- particiones protegidas: ofrecer a ZFS el disco de arranque seria destructivo
    comprobar(H::windowsPartitionTypeIsProtected("type=System"), "la particion de sistema esta protegida");
    comprobar(H::windowsPartitionTypeIsProtected("type=RECOVERY"), "recuperacion, sin distinguir caja");
    comprobar(H::windowsPartitionTypeIsProtected("isBoot=True|type=Basic"), "el disco de arranque");
    comprobar(!H::windowsPartitionTypeIsProtected("type=Basic"), "una basica no esta protegida");
    comprobar(!H::windowsPartitionTypeIsProtected(""), "el vacio no protege nada");
}

void caso17() {
    // --- troceo POSIX: el token vacio ESCRITO no es lo mismo que no haberlo
    {
        const auto v = H::posixShellSplitArgs("a '' b");
        comprobar(v.size() == 3 && v[1].empty(), "un '' escrito cuenta como argumento vacio");
        const auto v2 = H::posixShellSplitArgs("  ");
        comprobar(v2.empty(), "solo espacios no da ningun argumento");
    }
}

void caso18() {
    // --- el secreto no debe llegar al registro
    {
        const std::string m = H::maskedAgentArgvForLog({"--mutate-zfs-load-key", "ds", "SECRETO"});
        comprobar(!contains(m, "SECRETO"), "maskedAgentArgvForLog tapa la passphrase");
        comprobar(contains(m, "[secret]"), "y deja el marcador");
    }
}

void caso19() {
    // --- lo que ahora va con std::regex
    // Enmascarado: la orden real que construye withSudoCommand con la clave en octal.
    {
        const std::string oct = H::shPrintfOctalEscaped("rpq231");
        // A smart card paired to the account (macOS): sudo with a password is not even tried,
        // or the password would be spent as the card's PIN. The guard goes before sudo and the
        // password still travels on stdin.
        {
            zfsmgr::base::ConnectionProfile mac;
            mac.useSudo = true;
            mac.password = "x";
            mac.osType = "macOS";
            const std::string g = H::withSudoCommand(mac, "true");
            comprobar(contains(g, "sc_auth identities") && contains(g, "ZFSMGR_SUDO_SMARTCARD")
                          && g.find("sc_auth") < g.find("sudo -k -S"),
                      "sudo: la tarjeta se mira ANTES de sudo");
            comprobar(H::readsSudoPasswordFromStdin(g) && H::sudoStdin(mac, g, "") == "x\n",
                      "sudo: con la guarda, la contraseña sigue yendo por stdin");
            comprobar(H::looksLikeSudoSmartcardPin("ZFSMGR_SUDO_SMARTCARD")
                          && H::looksLikeSudoSmartcardPin("Enter PIN for 'Certificado PIV': ")
                          && !H::looksLikeSudoSmartcardPin("sudo: a password is required"),
                      "sudo: se reconoce la tarjeta que pide PIN");
        }
        const std::string cmd = "printf '%b\\n' '" + oct + "' | sudo -k -S -p '' sh -c 'zfs list'";
        const std::string m = H::maskCommandSecrets(cmd);
        comprobar(!contains(m, oct), "el secreto en octal no sobrevive al enmascarado");
        comprobar(contains(m, "'[secret]'"), "queda el marcador");
        comprobar(contains(m, "sudo -k -S"), "el resto de la orden se conserva");
    }
    comprobar(!contains(H::maskCommandSecrets("printf '%s\\n' 'rpq231' | sudo -S x"), "rpq231"),
              "tambien tapa la forma literal");
    // La bandera icase sustituye al (?i) de PCRE, que std::regex no entiende.
    comprobar(contains(H::maskCommandSecrets("PASSWORD: hunter2"), "[secret]"),
              "password en mayusculas tambien se tapa (icase, no (?i))");
    comprobar(!contains(H::maskCommandSecrets("PASSWORD: hunter2"), "hunter2"),
              "y el valor no queda");
    // La anticipacion (?=...) SI existe en ECMAScript: sin ella este caso no casaria.
    comprobar(contains(H::maskCommandSecrets("{ printf '%s\\n' 'x'; cat; } | sudo y"), "[secret]"),
              "la forma con ; cat depende de la anticipacion");
}

void caso20() {
    // --- Enmascarado de la SALIDA, que es otra cosa que la orden.
    //
    // Existe porque la clave privada del cliente TLS se leia ejecutando una orden, y su
    // salida se volcaba entera al registro: con `zfsmgr-cli -v` salia por la salida de
    // error, de donde se copia y se pega.
    {
        const std::string clave =
            "-----BEGIN PRIVATE KEY-----\nMIIEvQIBADANBgkq\nhkiG9w0BAQEFAASC\n"
            "-----END PRIVATE KEY-----\n";
        const std::string m = H::maskSecretOutput("antes\n" + clave + "despues\n");
        comprobar(!contains(m, "MIIEvQIBADANBgkq"), "el cuerpo de la clave privada no sobrevive");
        comprobar(contains(m, "-----BEGIN PRIVATE KEY-----"), "las marcas se conservan");
        comprobar(contains(m, "antes") && contains(m, "despues"), "el resto de la salida queda");
    }
    // Truncada a mitad: sin marca de cierre se recorta HASTA EL FINAL. Media clave sigue
    // siendo media clave, y es justo lo que deja un volcado interrumpido.
    comprobar(!contains(H::maskSecretOutput("-----BEGIN RSA PRIVATE KEY-----\nMIIEvQIBADAN"),
                        "MIIEvQIBADAN"),
              "una clave sin cierre tambien se tapa");
    // El paquete del lector de material TLS: se conserva la marca CON su ruta, que es lo
    // que sirve para diagnosticar, y se tira lo de dentro.
    {
        const std::string paq = "__ZFSMGR_TLS_BEGIN__:/etc/zfsmgr/tls/client.key\n"
                                "MIIEvQIBADANBgkq\n"
                                "__ZFSMGR_TLS_END__:/etc/zfsmgr/tls/client.key\n";
        const std::string m = H::maskSecretOutput(paq);
        comprobar(!contains(m, "MIIEvQIBADANBgkq"), "el material TLS no sobrevive");
        comprobar(contains(m, "/etc/zfsmgr/tls/client.key"), "la ruta del fichero se conserva");
    }
    // Lo normal es que no haya nada que tapar, y entonces el texto sale INTACTO: por aqui
    // pasa toda la salida de todas las ordenes.
    igual(H::maskSecretOutput("NAME  SIZE\nfc16  2.46T\n"), "NAME  SIZE\nfc16  2.46T\n",
          "una salida normal no se toca");
}

void caso21() {
    // --- Los avisos del transporte, que son PROSA y por eso no los redacta esta capa.
    //
    // Lo que se comprueba es que un aviso NO SE PIERDE cuando nadie ha conectado
    // traductor: sale con su etiqueta estable. Un aviso mudo por falta de traductor seria
    // peor que uno feo.
    {
        using zfsmgr::base::TransportSession;
        namespace BTr = zfsmgr::base::transport;
        TransportSession ses;
        std::string visto;
        ses.sink = [&visto](TransportSession::Level, const std::string&, const std::string& m) {
            visto = m;
        };
        ses.warning(TransportSession::Level::Warn, "local", {BTr::Warning::LocalTlsNeedsSudo, {}, {}});
        igual(visto, "local-tls-needs-sudo", "sin traductor sale la etiqueta, no el silencio");
        ses.warning(TransportSession::Level::Warn, "local",
                  {BTr::Warning::TunnelNotAcceptingTimedOut, {}, "5000"});
        igual(visto, "tunel-espera-agotada: 5000", "y el detalle se conserva");
        ses.warningSink = [&visto](TransportSession::Level, const std::string&,
                                 const BTr::WarningNote& a) {
            visto = std::string("traducido:") + BTr::labelOf(a.warning);
        };
        ses.warning(TransportSession::Level::Warn, "local", {BTr::Warning::NoSshpass, {}, {}});
        igual(visto, "traducido:no-sshpass", "con traductor puesto, manda el traductor");
    }
    // Y las decisiones tipificadas sobre los fallos: lo que antes se leia de una frase.
    {
        namespace BTr = zfsmgr::base::transport;
        comprobar(BTr::suggestsDaemonRevival(BTr::Failure::HandshakeFailed),
                  "un saludo TLS fallido invita a levantar el daemon");
        comprobar(!BTr::suggestsDaemonRevival(BTr::Failure::InvalidCertificates),
                  "unos certificados malos NO se arreglan levantando el daemon");
        comprobar(!BTr::deservesPenalty(BTr::Failure::TunnelBusy),
                  "ocupado no es roto: no se castiga la conexion");
        comprobar(BTr::looksLikeTls(BTr::Failure::CertificateMismatch) &&
                      !BTr::looksLikeTls(BTr::Failure::TunnelCannotBeBuilt),
                  "de TLS es lo de TLS, no lo de red");
    }
}

void caso22() {
    // --- El analizador DESESCAPA. Es la propiedad de la que depende la persistencia de
    // trabajos del daemon: guarda el texto escapado y lo vuelve a leer en cada arranque.
    //
    // Con un lector que no desescapa, ese ciclo no es idempotente: lo leido se vuelve a
    // escapar al guardar y las barras se DUPLICAN en cada vuelta. Medido con el lector
    // anterior: 1, 2, 4, 8 barras en cuatro vueltas. En maquinas reales se veian errores
    // como «pool or dataset is busy» seguidos de treinta barras.
    {
        namespace J = zfsmgr::base::json;
        J::Value v;
        std::string err;
        comprobar(J::parse("[{\"error\":\"linea1\\nlinea2\"}]", v, &err), "el array se analiza");
        const std::string leido = v.toArray().at(0)["error"].toString();
        igual(leido, "linea1\nlinea2", "el \\n vuelve a ser un salto de linea, no dos caracteres");
        // Y el ciclo completo: volver a serializar y analizar da lo MISMO.
        J::Value otra;
        comprobar(J::parse(J::toCompact(v), otra, &err), "lo serializado se vuelve a analizar");
        igual(otra.toArray().at(0)["error"].toString(), leido, "guardar y leer es idempotente");
    }

    igual(H::parseOpenZfsVersionText("zfs-2.3.3"), "2.3.3", "version de zfs");
    igual(H::parseOpenZfsVersionText("OpenZFS version: 2.4.1"), "2.4.1", "version de openzfs");
    // Un mayor absurdo delata que se ha pescado otra cosa.
    igual(H::parseOpenZfsVersionText("zpool 99.0.0"), "", "un mayor por encima de 10 se descarta");
    igual(H::parseOpenZfsVersionText("nada"), "", "sin version no inventa");
    igual(H::parseOpenZfsVersionText(""), "", "el vacio no revienta");
}

void caso23() {
    // --- Como se nombra un extremo de `cp`: cuatro formas, una sola salida.
    //
    // De esta regla depende DONDE se escribe, asi que esta aqui y no en el interprete.
    {
        namespace CS = zfsmgr::base::copyspec;
        const auto url = [](const char* t) {
            zfsmgr::base::ZfsmUrl u; std::string e;
            zfsmgr::base::parseZfsmUrl(t, u, e); return u;
        };
        const auto lee = [&](const char* texto, const char* comoUrl) {
            return CS::readEnd(texto, comoUrl ? url(comoUrl) : zfsmgr::base::ZfsmUrl{}, "local");
        };

        // Una ruta absoluta suelta es de la maquina de aqui.
        {
            const auto r = lee("/var/tmp/x", nullptr);
            comprobar(r.ok(), "cp: una ruta suelta vale");
            comprobar(r.end.kind == CS::EndKind::PlainPath, "cp: y es una ruta, no un dataset");
            igual(r.end.absolute, "/var/tmp/x", "cp: con su ruta");
            igual(r.end.connection, "local", "cp: en la maquina de aqui");
        }
        // **Lo que hacia falta mirar antes que la URL.** `resuelve()` lee una barra inicial
        // como ruta absoluta del ARBOL, asi que «/var/tmp/x» seria la conexion «var», el
        // pool «tmp» y el dataset «x». Dentro de `cp` eso no es lo que nadie quiere decir.
        {
            const auto r = lee("/var/tmp/x", "zfsm://var/tmp/x");
            comprobar(r.end.kind == CS::EndKind::PlainPath,
                      "cp: la barra inicial manda, aunque la URL diga otra cosa");
        }
        // Una ruta de OTRA maquina.
        {
            const auto r = lee("zfsm://unib+path/var/tmp/x", "zfsm://unib+path/var/tmp/x");
            comprobar(r.ok(), "cp: una ruta de otra maquina vale");
            igual(r.end.connection, "unib", "cp: con su maquina");
            igual(r.end.absolute, "/var/tmp/x", "cp: y la barra inicial repuesta");
        }
        // Un dataset, entero y acotado.
        {
            const auto r = lee("zfsm://unib/p/ds", "zfsm://unib/p/ds");
            comprobar(r.ok() && r.end.kind == CS::EndKind::Dataset, "cp: un dataset vale");
            igual(r.end.zfsName, "p/ds", "cp: con su nombre ZFS");
            igual(r.end.relative, "", "cp: y sin subruta");
            const auto s = lee("zfsm://unib/p/ds+content/fotos", "zfsm://unib/p/ds+content/fotos");
            igual(s.end.relative, "fotos", "cp: «+content» acota");
        }
        // Lo que se RECHAZA, en vez de interpretarse.
        igual(CS::labelOf(lee("zfsm://unib/p/ds+path/x", "zfsm://unib/p/ds+path/x").failure),
              CS::labelOf(CS::Failure::PathOnDataset), "cp: «+path» no cuelga de un dataset");
        igual(
            CS::labelOf(lee("zfsm://unib/p/ds+properties", "zfsm://unib/p/ds+properties").failure),
            CS::labelOf(CS::Failure::BadSection), "cp: una seccion que no nombra ficheros");
        igual(CS::labelOf(lee("/var/../etc/shadow", nullptr).failure),
              CS::labelOf(CS::Failure::EscapesTree),
              "cp: un «..» en la ruta");
        igual(CS::labelOf(
                  lee("zfsm://unib/p/ds+content/a/../../x", "zfsm://unib/p/ds+content/a/../../x")
                      .failure),
              CS::labelOf(CS::Failure::EscapesTree), "cp: ni en la subruta de un dataset");
        igual(CS::labelOf(lee("", nullptr).failure), CS::labelOf(CS::Failure::Empty),
              "cp: el vacio se dice");
        // Un nombre que SE PARECE a «..» pero no lo es: prohibirlo seria prohibir nombres
        // validos por parecido.
        comprobar(lee("/var/tmp/..copia", nullptr).ok(), "cp: «..copia» es un nombre legitimo");

        // --- `+path` para todas las ordenes: la ruta que nombra y la vuelta.
        {
            const auto p = CS::loosePathOf(url("zfsm://unib+path/etc/hosts"));
            comprobar(p.ok(), "path: una ruta suelta vale");
            igual(p.absolute, "/etc/hosts", "path: con la barra inicial repuesta");
            igual(p.connection, "unib", "path: y su maquina");
            igual(CS::loosePathOf(url("zfsm://unib+path")).absolute, "/",
                  "path: sin detalle es la raiz");
            igual(CS::loosePathOf(url("zfsm://w11+path/C:/Users/x")).absolute, "C:/Users/x",
                  "path: en Windows el primer tramo es la unidad");
            igual(CS::loosePathOf(url("zfsm://w11+path/c:")).absolute, "C:/",
                  "path: la unidad sola es su raiz, en mayuscula");
            igual(CS::labelOf(CS::loosePathOf(url("zfsm://unib/p/ds+path/x")).failure),
                  CS::labelOf(CS::Failure::PathOnDataset), "path: no cuelga de un dataset");
            igual(CS::labelOf(CS::loosePathOf(url("zfsm://unib+path/a/../etc")).failure),
                  CS::labelOf(CS::Failure::EscapesTree), "path: sin «..»");
            const auto u = CS::urlOfLoosePath("unib", "/etc/hosts");
            igual(zfsmgr::base::formatZfsmUrl(u), "zfsm://unib+path/etc/hosts",
                  "path: la vuelta da la misma URL");
            igual(zfsmgr::base::formatZfsmUrl(CS::urlOfLoosePath("w11", "C:\\Users\\x")),
                  "zfsm://w11+path/C:/Users/x", "path: la vuelta de Windows");
            igual(zfsmgr::base::formatZfsmUrl(CS::urlOfLoosePath("unib", "/")), "zfsm://unib+path",
                  "path: la vuelta de la raiz");
            igual(CS::labelOf(lee("zfsm://unib+path", "zfsm://unib+path").failure),
                  CS::labelOf(CS::Failure::NotAbsolute), "cp: copiar «/» entero no");
        }
        comprobar(lee("/var/tmp/uno..dos", nullptr).ok(), "cp: y «uno..dos» tambien");

        // Con que nombre aterriza en el destino.
        {
            const auto r = lee("/var/tmp/fotos", nullptr);
            igual(CS::landingName(r.end, ""), "fotos", "cp: aterriza con su ultimo tramo");
            igual(CS::landingName(r.end, "copia"), "copia", "cp: salvo que «--as» diga otra cosa");
            const auto d = lee("zfsm://unib/tank/datos/fotos", "zfsm://unib/tank/datos/fotos");
            igual(CS::landingName(d.end, ""), "fotos",
                  "cp: de un dataset, la HOJA de su nombre y no el nombre entero");
        }
    }
}

void caso24() {
    // --- La version MINIMA de OpenZFS, que decide si se deja instalar el agente.
    //
    // Cuatro estados y no un booleano, porque lo que hay que hacer en cada caso es
    // distinto: actualizar OpenZFS, cargar el modulo, instalarlo, o nada.
    {
        using S = H::OpenZfsSoporte;
        // Se compara por NOMBRE y no por el valor del enum: si falla, el mensaje dice
        // «esperaba sin-cargar, dio no-hay» en vez de «esperaba 2, dio 3».
        const auto soporte = [](const char* t) {
            switch (H::leeSoporteOpenZfs(t).soporte) {
                case S::Ok:               return std::string("ok");
                case S::DemasiadoAntigua: return std::string("demasiado-antigua");
                case S::SinCargar:        return std::string("sin-cargar");
                case S::NoHay:            return std::string("no-hay");
                case S::SinRespuesta:
                    return std::string("sin-respuesta");
            }
            return std::string("?");
        };

        // What `zfs version` says on Windows (OldLau, 2026-08-13): read as 2.4, so it passes.
        igual(soporte("zfswin-2.4.1rc14\nzfs-kmod-zfswin-2.4.1rc14"), "ok",
              "OpenZFS on Windows: zfswin-2.4.1rc14 is enough");
        igual(H::leeSoporteOpenZfs("zfswin-2.4.1rc14").version, "2.4",
              "OpenZFS on Windows: the version read is 2.4");

        igual(soporte("zfs-2.4.4-1"), "ok",
              "2.4.4 vale");
        igual(soporte("zfs-2.3.0-1"), "ok",
              "2.3.0 es justo el minimo y vale");
        igual(soporte("zfs-2.2.9-1"), "demasiado-antigua",
              "2.2.9 se queda corta por un pelo");
        igual(soporte("zfs-0.8.3-1"), "demasiado-antigua",
              "0.8.3 se queda corta");
        igual(soporte("zfs-3.0.0-1"), "ok",
              "un mayor por encima tambien vale");

        // **Lo que distingue «no esta» de «esta pero no carga».** Es el caso de mbp el
        // 2026-10-07: OpenZFS 2.4.3 instalada, kext sin cargar, y `zfs version` contestando
        // «The ZFS modules are not loaded». Tratarlo como «no hay OpenZFS» mandaria a
        // instalar lo que ya esta puesto.
        igual(soporte("The ZFS modules are not loaded."), "sin-cargar", "instalada pero sin cargar");
        igual(soporte("Failed to initialize libzfs library"), "sin-cargar", "libzfs que no inicializa es lo mismo");

        igual(soporte("zsh: command not found: zfs"), "no-hay", "sin zfs no hay nada");
        igual(soporte(""), "no-hay",
              "el vacio es «no hay»");

        // La version leida se conserva: el mensaje la nombra, y un error que dice QUE hay
        // vale mucho mas que uno que solo dice que no sirve.
        igual(H::leeSoporteOpenZfs("zfs-2.1.5-1").version, "2.1.5",
              "la version se conserva para poder nombrarla");
        comprobar(!H::textoDeSoporteOpenZfs(H::leeSoporteOpenZfs("zfs-2.1.5-1")).empty(),
                  "un veredicto malo trae explicacion");
        comprobar(H::textoDeSoporteOpenZfs(H::leeSoporteOpenZfs("zfs-2.4.4-1")).empty(),
                  "y uno bueno no dice nada");
        // El texto tiene que NOMBRAR el minimo, para no tener que adivinarlo.
        comprobar(H::textoDeSoporteOpenZfs(H::leeSoporteOpenZfs("zfs-2.1.5-1")).find("2.3")
                      != std::string::npos,
                  "y dice cual es el minimo");
    }

    {
        // `zpool status`, parsed: a degraded raidz with a disk gone and a log device.
        const auto st = H::parseZpoolStatus(
            "  pool: sback\n state: DEGRADED\nstatus: One or more devices could not be used\n"
            "\tbecause the label is missing.\naction: Replace the device using 'zpool replace'.\n"
            "  scan: scrub repaired 0B in 01:02:03 with 0 errors on Sun Oct 18 2026\nconfig:\n\n"
            "\tNAME                      STATE     READ WRITE CKSUM\n"
            "\tsback                     DEGRADED     0     0     0\n"
            "\t  raidz1-0                DEGRADED     0     0     0\n"
            "\t    ata-WDC_1             ONLINE       0     0     0\n"
            "\t    ata-HGST_2            ONLINE       0     0     3\n"
            "\t    123456789012          UNAVAIL      0     0     0  was /dev/sdc1\n"
            "\tlogs\t\n"
            "\t  nvme0n1p9               ONLINE       0     0     0\n"
            "\nerrors: No known data errors\n");
        comprobar(st.pool == "sback" && st.state == "DEGRADED", "status: pool y estado");
        comprobar(contains(st.status, "label is missing"), "status: la explicacion continuada");
        comprobar(contains(st.action, "zpool replace") && contains(st.scan, "scrub repaired"),
                  "status: accion y scrub");
        comprobar(st.errors == "No known data errors", "status: errores");
        comprobar(st.rows.size() == 7, "status: siete filas en el arbol");
        if (st.rows.size() == 7) {
            comprobar(st.rows[0].depth == 0 && !st.rows[0].leaf, "status: el pool, arriba");
            comprobar(st.rows[1].name == "raidz1-0" && st.rows[1].depth == 1 && !st.rows[1].leaf,
                      "status: el raidz es una agrupacion");
            comprobar(st.rows[3].cksum == "3" && st.rows[3].leaf && st.rows[3].depth == 2,
                      "status: los errores de un disco");
            comprobar(st.rows[4].state == "UNAVAIL" && st.rows[4].note == "was /dev/sdc1",
                      "status: el que falta, con lo que era");
            comprobar(
                st.rows[5].name == "logs" && st.rows[5].depth == 0 && st.rows[5].state.empty(),
                "status: una seccion");
            comprobar(st.rows[6].leaf && st.rows[6].depth == 1, "status: el disco de la seccion");
        }
    }
    {
        const auto rows = H::parseZpoolImportOutput(
            "   pool: p1\n     id: 1\n  state: FAULTED\n status: metadata corrupta\n"
            "         y sigue\n action: x\n\n   pool: p2\n     id: 2\n  state: ONLINE\n");
        comprobar(rows.size() == 2, "dos pools");
        comprobar(rows[0].pool == "p1" && rows[0].state == "FAULTED", "el primero");
        comprobar(contains(rows[0].reason, "y sigue"), "el status continuado se concatena");
        comprobar(rows[1].pool == "p2" && rows[1].guid == "2", "el segundo");
        // Un nombre con espacio no es un nombre de pool valido y se descarta.
        comprobar(H::parseZpoolImportOutput("   pool: mal nombre\n  state: ONLINE\n").empty(),
                  "un nombre invalido se descarta");
        // The tree of `zpool status`, with its NAME/STATE header: the devices still come out.
        const auto st = H::parseZpoolImportOutput(
            "  pool: ppal\n state: ONLINE\nconfig:\n\n\tNAME        STATE     READ WRITE CKSUM\n"
            "\tppal        ONLINE       0     0     0\n\t  mirror-0  ONLINE       0     0     0\n"
            "\t    sdb1    ONLINE       0     0     0\n\t    sdc1    ONLINE       0     0     0\n"
            "\nerrors: No known data errors\n");
        int hojas = 0;
        for (const auto& d : st.empty() ? std::vector<H::ImportableDevice>{} : st[0].devices) {
            hojas += d.leaf ? 1 : 0;
        }
        comprobar(st.size() == 1 && hojas == 2, "zpool status: las dos hojas del espejo");
    }
}

void caso25() {
    // --- JSON
    {
        namespace J = zfsmgr::base::json;
        J::Value v;
        std::string err;
        comprobar(J::parse("{\"b\":1,\"a\":\"x\"}", v, &err), "analiza un objeto simple");
        comprobar(v.isObject(), "la raiz es objeto");
        igual(v["a"].toString(), "x", "lee una cadena por clave");
        comprobar(v["b"].toInt() == 1, "lee un entero");
        comprobar(v["noexiste"].isNull(), "una clave ausente da nulo, no revienta");
        // Las claves salen ORDENADAS, que es lo que hace QJsonObject y de lo que depende
        // que el fichero no cambie en cada guardado.
        igual(J::toCompact(v), "{\"a\":\"x\",\"b\":1}", "las claves salen ordenadas");

        // La rareza de Qt que hay que replicar: el array vacio NO es «[]».
        J::Value raiz;
        raiz.set("vacio", J::Value(J::Array{}));
        igual(J::toIndented(raiz), "{\n    \"vacio\": [\n    ]\n}\n",
              "un array vacio se escribe como Qt, no como []");

        // Enteros como enteros: si saliera 47653.0 el fichero dejaria de ser legible.
        J::Value puerto;
        puerto.set("port", J::Value(47653));
        igual(J::toCompact(puerto), "{\"port\":47653}", "un entero no lleva decimales");

        // Escapes de ida y vuelta.
        J::Value esc;
        comprobar(J::parse("{\"k\":\"a\\\"b\\\\c\\nd\\u00f1\"}", esc, &err), "analiza escapes");
        igual(esc["k"].toString(), "a\"b\\c\nd\xc3\xb1", "los escapes se decodifican, \\u incluido");
        igual(J::toCompact(esc), "{\"k\":\"a\\\"b\\\\c\\nd\xc3\xb1\"}",
              "al escribir, lo no ASCII va crudo en UTF-8 y los control escapados");

        // Lo que debe RECHAZAR: un fichero corrupto no puede dar una config a medias.
        for (const char* malo : {"{", "{\"a\":}", "[1,]", "{'a':1}", "{\"a\":01}",
                                 "{\"a\":1}sobra", "", "nul", "{\"a\":1,}"}) {
            J::Value x;
            comprobar(!J::parse(malo, x, &err), std::string("rechaza JSON invalido: ") + malo);
        }
        comprobar(J::parse("{}", v, &err) && v.isObject(), "el objeto vacio si es valido");
        comprobar(J::parse("[]", v, &err) && v.isArray(), "el array vacio si es valido");
    }
}

void caso26() {
    // --- base64
    {
        igual(base64Encode(""), "", "base64 de vacio");
        igual(base64Encode("f"), "Zg==", "relleno de dos");
        igual(base64Encode("fo"), "Zm8=", "relleno de uno");
        igual(base64Encode("foo"), "Zm9v", "sin relleno");
        igual(base64Encode("\xff\xfe\xfd"), "//79", "bytes altos");
        std::string d;
        comprobar(base64Decode("Zm9vYmFy", d) && d == "foobar", "descodifica");
        comprobar(base64Decode("Zg==", d) && d == "f", "descodifica con relleno");
        comprobar(!base64Decode("Zm9v*", d), "rechaza un caracter fuera del alfabeto");
        // Ida y vuelta con todos los bytes posibles.
        std::string todos;
        for (int i = 0; i < 256; ++i) { todos.push_back(static_cast<char>(i)); }
        comprobar(base64Decode(base64Encode(todos), d) && d == todos,
                  "ida y vuelta con los 256 bytes");
    }
}

void caso27() {
    // --- cifrado de los secretos de la configuracion
    {
        using C = zfsmgr::base::SecretCipher;
        comprobar(C::isEncrypted("encv1$a$b"), "reconoce el prefijo");
        comprobar(!C::isEncrypted("una contrasena normal"), "no confunde texto en claro");

        std::string enc, err;
        comprobar(C::encryptEncv1("rpq231", "maestra", enc, err), "cifra");
        comprobar(C::isEncrypted(enc), "lo cifrado lleva el prefijo");
        comprobar(!contains(enc, "rpq231"), "el texto en claro NO aparece en la salida");
        std::string dec;
        comprobar(C::decryptEncv1(enc, "maestra", dec, err) && dec == "rpq231", "descifra");

        // Con la clave equivocada debe FALLAR y no dejar salida: si devolviera basura,
        // acabaria enviandose como contrasena de sudo.
        std::string mal;
        comprobar(!C::decryptEncv1(enc, "otra", mal, err), "rechaza la clave equivocada");
        comprobar(mal.empty(), "y no deja nada en la salida");

        // Manipular un byte del token invalida la firma. Se comprueba ANTES de descifrar.
        std::string roto = enc;
        roto[roto.size() - 3] = (roto[roto.size() - 3] == 'a') ? 'b' : 'a';
        comprobar(!C::decryptEncv1(roto, "maestra", mal, err), "rechaza un token manipulado");

        // Clave maestra vacia: cifrar asi seria una falsa sensacion de proteccion.
        comprobar(!C::encryptEncv1("x", "", enc, err), "rechaza cifrar sin clave maestra");

        // Formato invalido, sin reventar.
        comprobar(!C::decryptEncv1("encv1$solodospartes", "m", mal, err), "rechaza formato invalido");
        comprobar(!C::decryptEncv1("", "m", mal, err), "rechaza la entrada vacia");
    }
}

void caso28() {
    // --- traduccion entre ConnectionProfile y el JSON de disco
    {
        namespace CJ = zfsmgr::base::connjson;
        comprobar(CJ::ensurePort("SSH", 0) == 22, "sin puerto se asume el 22");
        comprobar(CJ::ensurePort("SSH", -1) == 22, "un puerto negativo tambien");
        comprobar(CJ::ensurePort("SSH", 2222) == 2222, "un puerto valido se respeta");

        zfsmgr::base::ConnectionProfile loc;
        loc.id = "local";
        comprobar(CJ::isLocalProfile(loc), "reconoce el perfil local por id");
        comprobar(CJ::shouldForceLocalSudo(loc), "el local en Unix va con sudo");
        loc.osType = "Windows 11";
        comprobar(!CJ::shouldForceLocalSudo(loc), "en Windows no, porque alli no hay sudo");
        loc.id = "otro"; loc.connType = "LOCAL"; loc.osType.clear();
        comprobar(CJ::isLocalProfile(loc), "tambien lo reconoce por conn_type");

        // decodeHexAsciiIfUuid imita a QByteArray::fromHex: SALTA lo no hexadecimal.
        const std::string hexUuid =
            "34346162636465662d313233342d353637382d396162632d646566303132333435363738";
        igual(CJ::decodeHexAsciiIfUuid(hexUuid), "44abcdef-1234-5678-9abc-def012345678",
              "decodifica el hexadecimal ASCII de un UUID");
        igual(CJ::decodeHexAsciiIfUuid("no es hex"), "", "lo que no da un UUID devuelve vacio");
        igual(CJ::decodeHexAsciiIfUuid(""), "", "el vacio no revienta");

        // Ida y vuelta por JSON.
        zfsmgr::base::ConnectionProfile p;
        p.id = "  c1  "; p.name = "  Mi conexion  "; p.connType = "SSH"; p.osType = "Linux";
        p.host = "  unib.local  "; p.port = 2222; p.sshAddressFamily = "IPv6";
        p.username = "linarese"; p.password = "secreto"; p.keyPath = "  /k  ";
        p.useSudo = true; p.daemonTlsPort = 40000;
        const auto obj = CJ::connectionToJson(p, "uid-local");
        igual(obj["id"].toString(), "c1", "el id se recorta al guardar");
        igual(obj["host"].toString(), "unib.local", "y el host");
        igual(obj["ssh_address_family"].toString(), "ipv6", "la familia se normaliza a minusculas");
        igual(obj["password"].toString(), "secreto", "config.json SI lleva la contrasena");
        const auto tr = CJ::connectionTrustToJson(p, "uid-local");
        comprobar(!tr.contains("password"),
                  "el almacen de confianza NO lleva contrasena: es su razon de ser");
        comprobar(tr.contains("daemon_tls_client_key_pem"), "y si lleva el material TLS");

        const auto vuelta = CJ::connectionFromJson(obj, "uid-local");
        igual(vuelta.id, "c1", "ida y vuelta del id");
        igual(vuelta.host, "unib.local", "ida y vuelta del host");
        comprobar(vuelta.port == 2222, "ida y vuelta del puerto");
        igual(vuelta.sshAddressFamily, "ipv6", "ida y vuelta de la familia");

        // Una familia desconocida se guarda como «auto», no se propaga la basura.
        p.sshAddressFamily = "loquesea";
        igual(CJ::connectionToJson(p, "").
                  operator[]("ssh_address_family").toString(), "auto",
              "una familia desconocida se guarda como auto");

        // El puerto TLS fuera de rango vuelve al de siempre.
        zfsmgr::base::json::Value malo;
        malo.set("daemon_tls_port", zfsmgr::base::json::Value(999999));
        comprobar(CJ::connectionFromJson(malo, "").daemonTlsPort == 47653,
                  "un puerto TLS imposible vuelve al 47653");

        // upsert sustituye por id sin distinguir caja, no duplica.
        zfsmgr::base::json::Array arr;
        comprobar(CJ::upsertConnectionJson(arr, p, "") && arr.size() == 1, "inserta");
        p.id = "C1"; p.host = "otro";
        comprobar(CJ::upsertConnectionJson(arr, p, "") && arr.size() == 1,
                  "sustituye por id sin distinguir caja, no duplica");
        igual(arr[0]["host"].toString(), "otro", "y se queda el nuevo valor");
        zfsmgr::base::ConnectionProfile sinId;
        comprobar(!CJ::upsertConnectionJson(arr, sinId, ""), "sin id no inserta");
    }
}

void caso29() {
    // --- abrir secretos y fundir el almacen de confianza
    //
    // Estaban escritas dos veces, y NO hacian lo mismo: la interfaz dejaba ganar al
    // almacen y el interprete al perfil. Con material viejo todavia en config.json, una
    // usaba el fresco y la otra el rancio. Aqui se fija cual manda.
    {
        namespace CJ = zfsmgr::base::connjson;
        namespace ST = zfsmgr::base::store;
        namespace J = zfsmgr::base::json;
        using zfsmgr::base::SecretCipher;

        const std::string maestra = "la-maestra";
        std::string cifrado;
        std::string err;
        comprobar(SecretCipher::encryptEncv1("secreto", maestra, cifrado, err), "cj: se prepara un cifrado");

        zfsmgr::base::ConnectionProfile p;
        p.id = "unibody";
        p.name = "Unibody";
        p.password = cifrado;
        ST::Warnings avisos;
        comprobar(CJ::openSecrets(p, maestra, avisos) && avisos.empty(), "cj: abre con la maestra buena");
        igual(p.password, "secreto", "cj: y deja el valor en claro");

        // Con la maestra equivocada el campo CONSERVA su cifrado, que es lo que impide que
        // alguien lo use creyendo que es el valor.
        zfsmgr::base::ConnectionProfile q;
        q.id = "unibody";
        q.name = "Unibody";
        q.password = cifrado;
        avisos.clear();
        comprobar(!CJ::openSecrets(q, "otra", avisos), "cj: con la maestra mala dice que no");
        igual(q.password, cifrado, "cj: y NO deja el campo a medias");
        comprobar(avisos.size() == 1 && avisos.front().reason == ST::Reason::CannotDecrypt,
                  "cj: con su motivo tipificado");
        igual(avisos.front().field, "password", "cj: diciendo que campo");
        igual(avisos.front().connection, "Unibody", "cj: y de que conexion");

        // Sin maestra ninguna, el motivo es otro: falta la clave, no es que no descifre.
        zfsmgr::base::ConnectionProfile r;
        r.id = "x"; r.password = cifrado;
        avisos.clear();
        comprobar(!CJ::openSecrets(r, "", avisos), "cj: sin maestra tampoco abre");
        comprobar(avisos.size() == 1 && avisos.front().reason == ST::Reason::MasterPasswordRequired,
                  "cj: y el motivo lo distingue");

        // La fusion: MANDA EL ALMACEN sobre lo que traiga el perfil.
        zfsmgr::base::ConnectionProfile viejo;
        viejo.id = "unibody";
        viejo.name = "Unibody";
        viejo.daemonTlsClientKeyPem = "clave-vieja-de-config";
        std::vector<zfsmgr::base::ConnectionProfile> perfiles{viejo};
        J::Value entrada;
        entrada.set("id", J::Value(std::string("unibody")));
        entrada.set("daemon_tls_client_key_pem", J::Value(std::string("clave-fresca-del-almacen")));
        entrada.set("daemon_tls_port", J::Value(12345));
        J::Value trust;
        trust.set("connections", J::Value(J::Array{entrada}));
        avisos.clear();
        CJ::mergeTrustStore(perfiles, trust, maestra, avisos);
        igual(perfiles.at(0).daemonTlsClientKeyPem, "clave-fresca-del-almacen",
              "cj: manda el almacen, que es donde se persiste lo negociado");
        comprobar(perfiles.at(0).daemonTlsPort == 12345, "cj: y su puerto");

        // Pero una entrada A MEDIAS no borra lo que el perfil si tenga.
        std::vector<zfsmgr::base::ConnectionProfile> perfiles2{viejo};
        J::Value vacia;
        vacia.set("id", J::Value(std::string("unibody")));
        J::Value trust2;
        trust2.set("connections", J::Value(J::Array{vacia}));
        CJ::mergeTrustStore(perfiles2, trust2, maestra, avisos);
        igual(perfiles2.at(0).daemonTlsClientKeyPem, "clave-vieja-de-config",
              "cj: una entrada vacia no borra lo que habia");

        // Una entrada del almacen SIN conexion que le corresponda se añade como conexion:
        // es material negociado con una maquina que sigue ahi, y tirarlo obliga a
        // renegociarlo por SSH. Lo hacia la interfaz y ahora lo hacen las dos.
        std::vector<zfsmgr::base::ConnectionProfile> ninguno;
        J::Value huerfana;
        huerfana.set("id", J::Value(std::string("fantasma")));
        huerfana.set("daemon_tls_client_key_pem", J::Value(std::string("k")));
        J::Value trust3;
        trust3.set("connections", J::Value(J::Array{huerfana}));
        CJ::mergeTrustStore(ninguno, trust3, maestra, avisos);
        comprobar(ninguno.size() == 1, "cj: una entrada huerfana se convierte en conexion");
        igual(ninguno.at(0).id, "fantasma", "cj: con su identificador");

        // --- El perfil «Local»: se sintetiza si no esta y se corrige si esta.
        std::vector<zfsmgr::base::ConnectionProfile> sinLocal;
        CJ::ensureLocalProfile(sinLocal, "uid-de-esta-maquina");
        comprobar(sinLocal.size() == 1, "local: se sintetiza cuando no hay ninguno");
        igual(sinLocal.at(0).id, zfsmgr::base::session::hostName(),
              "local: llamada como este ordenador, no «local» (red única)");
        igual(sinLocal.at(0).connType, "LOCAL", "local: y su tipo");
        igual(sinLocal.at(0).machineUid, "uid-de-esta-maquina", "local: con el uid que le dan");
        comprobar(!sinLocal.at(0).osType.empty(), "local: y el sistema de ESTA maquina");
        comprobar(!sinLocal.at(0).username.empty(), "local: nunca sin usuario");

        // Va DELANTE: es la maquina de uno, y aparecer la tercera en la lista no ayuda.
        std::vector<zfsmgr::base::ConnectionProfile> conOtra;
        zfsmgr::base::ConnectionProfile remota;
        remota.id = "unibody"; remota.name = "Unibody"; remota.connType = "SSH";
        conOtra.push_back(remota);
        CJ::ensureLocalProfile(conOtra, "uid");
        igual(conOtra.at(0).id, zfsmgr::base::session::hostName(), "local: se pone la primera");
        comprobar(conOtra.size() == 2, "local: sin tocar las demas");

        // Y si YA esta, se le corrigen los datos de la maquina en vez de duplicarlo: un
        // perfil copiado de otro equipo trae el uid y el sistema del sitio equivocado.
        std::vector<zfsmgr::base::ConnectionProfile> conLocalRancio;
        zfsmgr::base::ConnectionProfile viejoLocal;
        viejoLocal.id = "local"; viejoLocal.name = "Local"; viejoLocal.connType = "LOCAL";
        viejoLocal.machineUid = "uid-de-otro-equipo";
        viejoLocal.osType = "Windows";
        conLocalRancio.push_back(viejoLocal);
        CJ::ensureLocalProfile(conLocalRancio, "uid-de-esta");
        comprobar(conLocalRancio.size() == 1, "local: no se duplica el que ya hay");
        igual(conLocalRancio.at(0).machineUid, "uid-de-esta", "local: con el uid corregido");
        comprobar(conLocalRancio.at(0).osType != "Windows" || sinLocal.at(0).osType == "Windows",
                  "local: y el sistema corregido al de esta maquina");

        // Una maquina que no sirve —ni agente ni OpenZFS— no tiene Local: se quita la que hubiera
        // y las demas se quedan.
        std::vector<zfsmgr::base::ConnectionProfile> mando = conOtra;
        CJ::ensureLocalProfile(mando, "uid", /*serves=*/false);
        comprobar(mando.size() == 1 && mando.at(0).id == "unibody",
                  "local: en un cliente sin agente ni ZFS no hay conexion Local");
        std::vector<zfsmgr::base::ConnectionProfile> vacio;
        CJ::ensureLocalProfile(vacio, "uid", /*serves=*/false);
        comprobar(vacio.empty(), "local: ni se sintetiza");
        // Y la deteccion se puede forzar, que es como lo prueba la bateria.
        setenv("ZFSMGR_LOCAL_CONNECTION", "0", 1);
        comprobar(!CJ::localMachineServes(), "local: ZFSMGR_LOCAL_CONNECTION=0 dice que no sirve");
        setenv("ZFSMGR_LOCAL_CONNECTION", "1", 1);
        comprobar(CJ::localMachineServes(), "local: y =1 que si");
        unsetenv("ZFSMGR_LOCAL_CONNECTION");
    }
}

void caso30() {
    // --- los analizadores de listings
    //
    // Las muestras son SALIDA REAL de esta máquina, no ejemplos inventados: es lo que
    // distingue una prueba que sujeta algo de una que repite lo que el código ya hace.
    {
        namespace L = zfsmgr::base::listings;
        std::string err;

        // `zpool list -j`, recortado a un pool con sus campos.
        const std::string zpoolJson =
            R"({"output_version":{"command":"zpool list","vers_major":0,"vers_minor":1},)"
            R"("pools":{"fc16":{"name":"fc16","type":"POOL","state":"ONLINE",)"
            R"("pool_guid":"6150128433348792083","properties":{)"
            R"("size":{"value":"2.46T","source":{"type":"NONE","data":"-"}},)"
            R"("free":{"value":"763G","source":{"type":"NONE","data":"-"}},)"
            R"("capacity":{"value":"69%","source":{"type":"NONE","data":"-"}},)"
            R"("health":{"value":"ONLINE","source":{"type":"NONE","data":"-"}}}}}})";
        std::vector<L::Pool> ps;
        comprobar(L::pools(zpoolJson, ps, err) && err.empty(), "listados: se analiza zpool list -j");
        comprobar(ps.size() == 1, "listados: un pool");
        igual(ps.at(0).name, "fc16", "listados: su nombre");
        igual(ps.at(0).health, "ONLINE", "listados: su salud, de properties");
        igual(ps.at(0).size, "2.46T", "listados: su tamaño");
        igual(ps.at(0).used, "69%", "listados: y el uso tal cual, sin tocar");
        igual(ps.at(0).guid, "6150128433348792083", "listados: y el guid");

        // Sin pools NO es un error: macOS no imprime nada y sale con 0.
        comprobar(L::pools("", ps, err) && ps.empty() && err.empty(),
                  "listados: una salida vacia son cero pools, no un fallo");
        comprobar(L::pools("   \n", ps, err), "listados: ni con espacios");
        // Pero un JSON roto SI lo es.
        comprobar(!L::pools("{esto no es json", ps, err), "listados: un JSON roto si falla");
        comprobar(!err.empty(), "listados: y dice por que");

        // El TSV de --dump-zfs-list-all: diez columnas, salida real.
        const std::string tsv =
            "fc16/dockvols\t9566138329724705167\t464G\t1.16x\taes-256-gcm\tmar mar  3 19:06 2026\t33.3G\tyes\t/var/lib/docker/volumes\ton\n"
            "fc16/dockvols/axigen\t5564728462171259101\t127G\t1.21x\taes-256-gcm\tmar mar  3 19:07 2026\t127G\tyes\t/var/lib/docker/volumes/axigen\ton\n"
            "fc16/dockvols@ayer\t123\t0B\t1.00x\taes-256-gcm\tmar mar  3 19:07 2026\t33.3G\t-\t-\t-\n";
        const auto es = L::entries(tsv);
        comprobar(es.size() == 3, "listados: tres entradas");
        igual(es.at(0).name, "fc16/dockvols", "listados: el nombre");
        igual(es.at(0).mountpoint, "/var/lib/docker/volumes", "listados: el punto de montaje");
        igual(es.at(0).encryption, "aes-256-gcm", "listados: el cifrado");
        comprobar(!es.at(0).isSnapshot(), "listados: un dataset no es instantanea");
        comprobar(es.at(2).isSnapshot(), "listados: y una con @ si");

        // Una linea con columnas de menos se SALTA: rellenar corrido enseñaria el punto de
        // montaje donde va el guid.
        const auto pocas = L::entries("solo\tdos\nfc16\t1\t2\t3\t4\t5\t6\t7\t8\t9\n");
        comprobar(pocas.size() == 1, "listados: la linea corta se salta");
        igual(pocas.at(0).name, "fc16", "listados: y la buena entra");

        // `zfs get -j all`.
        const std::string getJson =
            R"({"datasets":{"fc16/x":{"properties":{)"
            R"("compression":{"value":"lz4","source":{"type":"LOCAL","data":"-"}},)"
            R"("atime":{"value":"on","source":{"type":"INHERITED","data":"fc16"}}}}}})";
        std::vector<L::Property> props;
        comprobar(L::properties(getJson, props, err), "listados: se analiza zfs get -j");
        comprobar(props.size() == 2, "listados: dos propiedades");
        igual(props.at(0).name, "atime", "listados: ordenadas por nombre");
        igual(props.at(0).source, "inherited from fc16",
              "listados: el origen heredado dice de donde, como `zfs get -o source`");

        // El origen se escribe COMO LO ESCRIBE `zfs get -H -o source`, y no es cosmetico:
        // el «-» es la marca de una propiedad CALCULADA —`used`, `creation`— y es lo que
        // mira la regla que decide si se puede escribir encima. El JSON trae
        // «{"type":"DEFAULT","data":"-"}», asi que quedarse con `data` dejaba en «-» todo
        // lo que estuviera por omision y hacia que `atime`, `quota` y `recordsize`
        // salieran como si no se pudieran cambiar. Contrastado con la salida real de
        // `zfs get` sobre fc16/user.
        const std::string origenes =
            R"({"datasets":{"d":{"properties":{)"
            R"("atime":{"value":"on","source":{"type":"DEFAULT","data":"-"}},)"
            R"("used":{"value":"1","source":{"type":"NONE","data":"-"}},)"
            R"("mountpoint":{"value":"/x","source":{"type":"RECEIVED","data":"-"}},)"
            R"("quota":{"value":"none","source":{"type":"LOCAL","data":"-"}},)"
            R"("xattr":{"value":"sa","source":{"type":"INHERITED","data":"padre"}}}}}})";
        std::vector<L::Property> orig;
        comprobar(L::properties(origenes, orig, err), "listados: se analizan los origenes");
        std::map<std::string, std::string> porNombre;
        for (const L::Property& pr : orig) {
            porNombre[pr.name] = pr.source;
        }
        igual(porNombre["atime"], "default", "listados: DEFAULT no es «-»");
        igual(porNombre["used"], "-", "listados: NONE si es «-», que es lo calculado");
        igual(porNombre["mountpoint"], "received", "listados: RECEIVED");
        igual(porNombre["quota"], "local", "listados: LOCAL");
        igual(porNombre["xattr"], "inherited from padre", "listados: INHERITED con su padre");

        // Y lo que de verdad importaba: con el origen bien, la regla deja escribir encima
        // de lo que esta por omision — que es la mayoria de las propiedades de un dataset
        // recien creado.
        comprobar(zfsmgr::base::zfsprops::isInlineEditable("atime", "filesystem",
                                                          porNombre["atime"], "off",
                                                          zfsmgr::base::zfsprops::Platform::Linux),
                  "listados: una propiedad por omision SI se puede cambiar");
        comprobar(!zfsmgr::base::zfsprops::isInlineEditable("used", "filesystem",
                                                           porNombre["used"], "off",
                                                           zfsmgr::base::zfsprops::Platform::Linux),
                  "listados: y una calculada no");
        igual(props.at(1).value, "lz4", "listados: y el valor");

        // `zpool get -j all` es el MISMO formato con la seccion cambiada: los objetos
        // cuelgan de «pools» y no de «datasets». Fixture recortado de una salida real de
        // OpenZFS 2.4 —incluido el `feature@`, que es de donde salen las «capacidades»
        // del pool: no son otra consulta, son un filtro sobre estas mismas propiedades.
        const std::string getPool =
            R"({"output_version":{"command":"zpool get"},"pools":{"fc16":{"name":"fc16",)"
            R"("properties":{)"
            R"("size":{"value":"2.46T","source":{"type":"NONE","data":"-"}},)"
            R"("capacity":{"value":"69%","source":{"type":"NONE","data":"-"}},)"
            R"("feature@lz4_compress":{"value":"active","source":{"type":"LOCAL","data":"-"}}}}}})";
        std::vector<L::Property> pp;
        comprobar(L::poolProperties(getPool, pp, err), "listados: se analiza zpool get -j");
        comprobar(pp.size() == 3, "listados: las tres propiedades del pool");
        igual(pp.at(0).name, "capacity", "listados: ordenadas por nombre tambien aqui");
        igual(pp.at(1).name, "feature@lz4_compress", "listados: la capacidad es una propiedad");
        igual(pp.at(1).value, "active", "listados: con su valor");
        igual(pp.at(2).name, "size", "listados: y la ultima por orden alfabetico");

        // Los controles negativos de la seccion: cada lector mira la SUYA. Si
        // `propiedadesDePool` mirase «datasets» —o al reves— no fallaria: devolveria una
        // lista VACIA, que es peor, porque parece un pool sin propiedades.
        std::vector<L::Property> cruzado;
        comprobar(L::properties(getPool, cruzado, err) && cruzado.empty(),
                  "listados: zfs get NO lee la seccion de pools");
        comprobar(L::poolProperties(getJson, cruzado, err) && cruzado.empty(),
                  "listados: y zpool get NO lee la de datasets");
        // Una salida vacia no es un error: es una maquina sin nada que contar.
        comprobar(L::poolProperties("", cruzado, err) && cruzado.empty(),
                  "listados: salida vacia de zpool get no es un fallo");
        comprobar(!L::poolProperties("{esto no es json", cruzado, err),
                  "listados: pero la basura si lo es");
    }
}

void caso31() {
    // --- el destino de la programacion: la URL de un dataset, y sus dos mitades
    {
        namespace G = zfsmgr::base::gsa;
        std::string c, d;
        comprobar(G::splitTarget("zfsm://unibody/tank/copias", c, d) && c == "unibody"
                      && d == "tank/copias",
                  "gsa: el destino se parte en conexión y dataset");
        comprobar(!G::splitTarget("unibody::tank/copias", c, d), "gsa: «::» no es un destino");
        comprobar(!G::splitTarget("zfsm://solomaquina", c, d), "gsa: una conexión sola tampoco");
        comprobar(!G::splitTarget("", c, d), "gsa: ni el vacío");
    }
}

void caso32() {
    // --- por dónde van los bytes, y desde dónde se reanuda
    //
    // Fase 0 de docs/diseno_tecnico_transferencias.md: las DECISIONES de una transfer,
    // que se pueden probar sin mover un byte. Lo que se fija son los NOES y su orden, porque
    // el orden es lo que hace que el motivo sea util: decir «no hay daemon» cuando el
    // problema es que un extremo es Windows manda a instalar algo que no arregla nada.
    {
        namespace TR = zfsmgr::base::transfer;
        auto ext = [](const char* c, const char* o, bool win, bool dae, bool job) {
            TR::Endpoint e;
            e.connection = c; e.object = o;
            e.isWindows = win; e.hasDaemon = dae; e.supportsJobs = job;
            return e;
        };
        const TR::Endpoint snapOk = ext("local", "p/d@lunes", false, true, true);
        const TR::Endpoint dsOk   = ext("unibody", "t/copias", false, true, true);

        // El caso bueno: los dos con daemon y con trabajos. Se pueden probar los TRES, y
        // en ese orden.
        const TR::Plan buena = TR::makePlan(snapOk, dsOk, false);
        comprobar(buena.ok() && buena.routes.size() == 3, "transferencia: los tres caminos");
        comprobar(buena.routes.at(0) == TR::Route::AsyncJob
                      && buena.routes.at(1) == TR::Route::DaemonToDaemon
                      && buena.routes.at(2) == TR::Route::SshPipeline,
                  "transferencia: y en orden de preferencia");

        // **La tuberia SSH no necesita daemon en ningun extremo**: manda `zfs send` y
        // `zfs recv` por SSH. Es lo que queda cuando no hay daemon, y por eso una copia
        // entre dos maquinas sin agente sigue siendo posible.
        const TR::Endpoint sinNada = ext("unibody", "t/copias", false, false, false);
        const TR::Plan pelada = TR::makePlan(ext("local", "p/d@x", false, false, false), sinNada,
                                           false);
        comprobar(pelada.ok() && pelada.routes.size() == 1
                      && pelada.routes.at(0) == TR::Route::SshPipeline,
                  "transferencia: sin daemon en ninguno, queda la tuberia SSH");

        // Con daemon en los dos pero sin trabajos: se cae el asincrono y quedan dos.
        const TR::Endpoint sinJobs = ext("unibody", "t/copias", false, true, false);
        const TR::Plan dos = TR::makePlan(snapOk, sinJobs, false);
        comprobar(dos.routes.size() == 2 && dos.routes.at(0) == TR::Route::DaemonToDaemon,
                  "transferencia: sin trabajos, la interfaz aun tiene dos caminos");

        // Y para quien NO puede esperar, los otros dos no son un respaldo: son otra cosa
        // que no puede hacer. Mejor decir que no que empezar algo que se va a cortar.
        comprobar(TR::makePlan(snapOk, sinJobs, true).failure == TR::Failure::NoJobSupport,
                  "transferencia: quien no puede esperar solo tiene el asincrono");
        comprobar(TR::makePlan(snapOk, sinJobs, true).routes.empty(),
                  "transferencia: y no se le ofrece ninguno");
        comprobar(TR::makePlan(snapOk, dsOk, true).routes.size() == 1,
                  "transferencia: con trabajos en los dos, si");

        // EL ORDEN de los noes. Windows corta TODO, no solo un camino: los dos primeros
        // necesitan tuberia y el tercero es un guion POSIX que alli no se ejecuta.
        const TR::Endpoint win = ext("oldlau", "wp/d", true, true, true);
        comprobar(TR::makePlan(snapOk, win, false).failure == TR::Failure::WindowsEndpoint,
                  "transferencia: Windows corta aunque tenga daemon y trabajos");
        comprobar(TR::makePlan(snapOk, win, false).routes.empty(),
                  "transferencia: y no deja ningun camino que probar");
        // Y lo que no depende del camino corta antes que Windows.
        comprobar(TR::makePlan(ext("local", "p/d", false, true, true), win, false).failure
                      == TR::Failure::SourceIsNotSnapshot,
                  "transferencia: «el origen no es instantanea» manda sobre Windows");
        comprobar(TR::makePlan(snapOk, snapOk, false).failure == TR::Failure::SameObject,
                  "transferencia: el mismo objeto, lo primero de todo");
        comprobar(TR::makePlan(snapOk, ext("unibody", "t/c@ya", false, true, true), false).failure
                      == TR::Failure::TargetIsNotDataset,
                  "transferencia: no se recibe SOBRE una instantanea");

        // Cada motivo con su texto, y ninguno repetido: es lo que se enseña.
        std::set<std::string> textos;
        for (const TR::Failure f : {TR::Failure::SameObject, TR::Failure::SourceIsNotSnapshot,
                                  TR::Failure::TargetIsNotDataset, TR::Failure::WindowsEndpoint,
                                  TR::Failure::NoJobSupport}) {
            comprobar(!TR::labelOf(f).empty(), "transferencia: el motivo tiene texto");
            textos.insert(TR::labelOf(f));
        }
        comprobar(textos.size() == 5, "transferencia: y los cinco son distintos");

        // --- el testigo de reanudacion
        //
        // ESTO es lo que costo una tarde en su dia: las copias van con -R, o sea toda la
        // jerarquia en un flujo, y al cortarse ZFS deja el testigo en el dataset que estaba
        // recibiendo, que casi NUNCA es la raiz. Mirar solo la raiz decia «no hay nada que
        // reanudar» con 247 MB ya transferidos.
        const std::string enElHijo =
            "t/copias\t-\n"
            "t/copias/uno\t-\n"
            "t/copias/dos\t1-e7c3a...-token\n";
        const auto rHijo = TR::resumeToken("t/copias", enElHijo);
        comprobar(rHijo.any(), "transferencia: el testigo se encuentra en el DESCENDIENTE");
        igual(rHijo.heldBy, "t/copias/dos", "transferencia: y se dice en cual estaba");

        // El del propio objetivo manda sobre los de sus descendientes.
        const std::string enLosDos =
            "t/copias\tTESTIGO-RAIZ\n"
            "t/copias/dos\tTESTIGO-HIJO\n";
        igual(TR::resumeToken("t/copias", enLosDos).heldBy, "t/copias",
              "transferencia: el del objetivo manda sobre el del hijo");

        // --- lo que contestan los dos extremos al lanzar un trabajo
        //
        // Se leen aparte de ir a buscarlos, para poder fijar QUE se descarta. Y lo que se
        // descarta es lo importante: un testigo que no mide 64 no viene recortado, es que no
        // es la respuesta que se esperaba, y seguir con el dejaria al emisor hablando con
        // quien no debe.
        {
            const std::string bueno =
                "PORT=41235\n"
                "TOKEN=0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef\n";
            const auto e = TR::readListen(bueno);
            comprobar(e.ok() && e.port == 41235, "escucha: puerto y testigo");
            igual(std::to_string(e.token.size()), "64", "escucha: el testigo mide 64");

            comprobar(!TR::readListen("PORT=41235\nTOKEN=corto\n").ok(),
                      "escucha: un testigo corto NO vale");
            comprobar(!TR::readListen("TOKEN=0123456789abcdef0123456789abcdef"
                                      "0123456789abcdef0123456789abcdef\n").ok(),
                      "escucha: sin puerto tampoco");
            comprobar(!TR::readListen("PORT=0\nTOKEN=0123456789abcdef0123456789abcdef"
                                      "0123456789abcdef0123456789abcdef\n").ok(),
                      "escucha: el puerto cero no es un puerto");
            comprobar(!TR::readListen("").ok(), "escucha: sin respuesta, nada");
            // Lineas de mas no estorban: el daemon puede escribir avisos por delante.
            comprobar(TR::readListen("INFO algo\n" + bueno).ok(),
                      "escucha: lo que no reconoce se salta");

            igual(TR::readJobId("JOB_ID=2a538be8659bd62d\n"), "2a538be8659bd62d",
                  "trabajo: el identificador");
            igual(TR::readJobId("algo\nJOB_ID=abc\nmas\n"), "abc",
                  "trabajo: aunque venga rodeado");
            igual(TR::readJobId("sin identificador"), "",
                  "trabajo: y sin el, vacio");

            // Los cinco puntos donde puede romperse, con su texto y ninguno repetido: cada
            // uno lleva a un sitio distinto —uno es del receptor, otro de la red, otro del
            // emisor— y confundirlos manda a mirar donde no es.
            std::set<std::string> ft;
            for (const TR::JobFailure f :
                 {TR::JobFailure::ReceiverNotListening, TR::JobFailure::BadListenAnswer,
                  TR::JobFailure::NoReturnAddress, TR::JobFailure::SenderDidNotStart,
                  TR::JobFailure::NoJobId}) {
                comprobar(!TR::labelOf(f).empty(), "trabajo: el fallo tiene texto");
                ft.insert(TR::labelOf(f));
            }
            comprobar(ft.size() == 5, "trabajo: y los cinco son distintos");
        }

        // --- donde se recibe DE VERDAD
        //
        // No es el dataset sobre el que se pulso: se le anade el nombre del origen. Este
        // detalle es tambien el que hace que buscar el testigo de reanudacion sobre el
        // dataset pulsado no encuentre nada — hay que buscarlo sobre ESTE.
        igual(TR::actualDestination("p/datos", "t/respaldos"), "t/respaldos/datos",
              "destino: se anade el nombre del origen");
        igual(TR::actualDestination("p/a/b/datos", "t/respaldos"), "t/respaldos/datos",
              "destino: solo la hoja, no la ruta entera");
        // Si el destino ya acaba en ese nombre se toma tal cual: copiar dos veces al mismo
        // sitio dejaria «respaldos/datos/datos».
        igual(TR::actualDestination("p/datos", "t/respaldos/datos"), "t/respaldos/datos",
              "destino: si ya acaba en el nombre, no se repite");
        igual(TR::actualDestination("p/datos", "t/datos"), "t/datos",
              "destino: aunque sea el primer nivel");
        // Un pool entero como origen: su «hoja» es el propio nombre del pool.
        igual(TR::actualDestination("wpool", "t/respaldos"), "t/respaldos/wpool",
              "destino: un pool entero tambien lleva su nombre");
        igual(TR::actualDestination("p/datos", ""), "", "destino: sin destino, nada que componer");

        // --- en que ORDEN se aplican las propiedades de un borrador
        //
        // El de CREACION: como el usuario las fue tocando, de la mas antigua a la mas nueva.
        // No es estetico. `canmount=on` DISPARA el montaje usando el `mountpoint` que haya
        // en ese instante, asi que el orden decide DONDE se monta. El 2026-08-26 se aplico
        // `canmount` antes que `mountpoint` y ZFS intento montar en el punto anterior, que
        // era el directorio de trabajo del usuario. Y ni siquiera era alfabetico: salia de
        // un conjunto sin orden definido.
        {
            namespace HH = zfsmgr::base::helpers;
            // Se respeta lo que hizo el usuario, sea cual sea.
            {
                const auto orden = HH::datasetPropertyApplyOrder({"canmount", "mountpoint"},
                                                                 {"mountpoint", "canmount"});
                igual(orden.at(0), "mountpoint", "orden: el que se anoto, no el alfabetico");
                igual(orden.at(1), "canmount", "orden: y el segundo detras");
            }
            // Y TAMBIEN al reves: si el usuario toco canmount primero, eso es lo que se
            // ejecuta. La aplicacion reproduce, no corrige.
            {
                const auto orden = HH::datasetPropertyApplyOrder({"canmount", "mountpoint"},
                                                                 {"canmount", "mountpoint"});
                igual(orden.at(0), "canmount", "orden: se reproduce aunque sea el peligroso");
                igual(orden.at(1), "mountpoint", "orden: sin reordenar por nuestra cuenta");
            }
            // Lo que no llego a anotarse va detras, y alfabetico para que sea repetible.
            {
                const auto orden = HH::datasetPropertyApplyOrder(
                    {"canmount", "compression", "mountpoint", "atime"}, {"mountpoint"});
                igual(orden.at(0), "mountpoint", "orden: lo anotado primero");
                igual(orden.at(1), "atime", "orden: lo no anotado, alfabetico");
                igual(orden.at(2), "canmount", "orden: y sigue alfabetico");
                igual(orden.at(3), "compression", "orden: hasta el final");
            }
            // Una anotacion de algo que ya no se toca no debe colarse en la salida.
            {
                const auto orden = HH::datasetPropertyApplyOrder({"atime"},
                                                                 {"mountpoint", "atime"});
                comprobar(orden.size() == 1 && orden.at(0) == "atime",
                          "orden: lo anotado que ya no se toca no se ejecuta");
            }
            comprobar(HH::datasetPropertyApplyOrder({}, {}).empty(),
                      "orden: sin propiedades no hay nada que ordenar");
        }

        // --- que significa que la sonda de importables no encuentre nada
        //
        // «No hay ninguno» y «no puedo mirar» se leen IGUAL en `zpool import`: las dos dicen
        // «no pools available to import». Distinguirlas es todo el asunto — antes la interfaz
        // soltaba el aviso del permiso SIEMPRE que la lista salia vacia, aunque de verdad no
        // hubiera nada que importar.
        {
            namespace HH = zfsmgr::base::helpers;
            using D = HH::ImportProbeDiagnosis;

            // Hay pools: no hay nada que explicar, aunque la salida trajera marcas.
            comprobar(HH::readImportProbe("__ZFSMGR_DISCOS_ILEGIBLES__\n", true).diagnosis
                          == D::PoolsFound,
                      "sonda: con pools encontrados no se diagnostica nada");

            // Se puede mirar y no hay ninguno: CALLARSE es la respuesta correcta.
            comprobar(HH::readImportProbe("no pools available to import\n", false).diagnosis
                          == D::NothingToImport,
                      "sonda: sin marca es que no hay pools, no que falte permiso");

            // No se puede leer el disco: falta el permiso, y se dice cual es el disco.
            {
                const auto r = HH::readImportProbe(
                    "no pools available to import\n__ZFSMGR_DISCOS_ILEGIBLES__\n"
                    "__ZFSMGR_DISCO_ILEGIBLE__ /dev/disk2s1\n",
                    false);
                comprobar(r.diagnosis == D::DisksUnreadable, "sonda: discos ilegibles");
                igual(r.device, "/dev/disk2s1", "sonda: dice QUE disco no puede leer");
            }

            // Ilegibles PERO el permiso cambio despues de arrancar: lo probable es que se
            // acabe de conceder y falte reiniciar el agente. Es el caso que costo media hora
            // el 2026-08-25 y del que ninguna documentacion avisa.
            {
                const auto r = HH::readImportProbe(
                    "no pools available to import\n__ZFSMGR_DISCOS_ILEGIBLES__\n"
                    "__ZFSMGR_DISCO_ILEGIBLE__ /dev/disk2s1\n__ZFSMGR_TCC_TRAS_ARRANQUE__\n",
                    false);
                comprobar(r.diagnosis == D::ProbablyNeedsRestart,
                          "sonda: permiso cambiado tras arrancar -> reiniciar el agente");
                igual(r.device, "/dev/disk2s1", "sonda: el disco tambien en ese caso");
            }

            // Sin la marca del dispositivo el diagnostico sigue valiendo: el aviso saldra
            // hablando de «los discos» en vez de nombrar uno.
            comprobar(HH::readImportProbe("__ZFSMGR_DISCOS_ILEGIBLES__\n", false).device.empty(),
                      "sonda: sin marca de dispositivo, no se inventa uno");
        }

        // --- un envio que sale con 0 pero no movio un byte
        //
        // Salir con 0 no es haber copiado. Un envio COMPLETO sin un solo byte no ha
        // copiado nada —un dataset lleva al menos sus metadatos—, y darlo por hecho es
        // indistinguible de una transfer que funciono. Con base o con testigo SI puede
        // ser cero legitimamente, y por eso la regla mira los tres datos y no solo los
        // bytes: sin eso, un incremental sin novedades pasaria a ser un error.
        comprobar(TR::fullSendMovedNothing(0, "", ""),
                  "0 bytes en un envio completo es un fallo");
        comprobar(!TR::fullSendMovedNothing(0, "p/datos@ayer", ""),
                  "0 bytes en un incremental puede ser legitimo");
        comprobar(!TR::fullSendMovedNothing(0, "", "1-abc-f0-789c"),
                  "0 bytes al reanudar puede ser legitimo");
        comprobar(!TR::fullSendMovedNothing(854056, "", ""),
                  "con bytes movidos no hay nada que denunciar");
        comprobar(!TR::fullSendMovedNothing(1, "", ""),
                  "un solo byte ya basta para no denunciarlo");
        comprobar(TR::fullSendMovedNothing(0, "   ", "  "),
                  "espacios en blanco no cuentan como base ni como testigo");

        // --- descartar una recepcion a medias
        //
        // Existe como verbo propio porque la alternativa no es «reanuda»: mientras el
        // testigo este puesto, ZFS rechaza cualquier flujo NUEVO, y reanudar hereda las
        // banderas metidas dentro del testigo.
        {
            namespace RQ = zfsmgr::commands::requests;
            const std::vector<std::string> a = RQ::abortResumableReceive("p596/user");
            comprobar(a.size() == 2 && a[0] == "--mutate-zfs-recv-abort" && a[1] == "p596/user",
                      "descartar recepcion: verbo y dataset");
            comprobar(RQ::abortResumableReceive("").empty(),
                      "descartar recepcion: sin dataset no se manda nada");
            comprobar(RQ::abortResumableReceive("   ").empty(),
                      "descartar recepcion: solo espacios tampoco");
            // Tiene que contar como MUTACION: si una llega al daemon y no hay respuesta,
            // la regla es no reintentarla por SSH.
            comprobar(zfsmgr::base::transport::isMutatingAgentCommand(RQ::abortResumableReceive("p/u")),
                      "descartar recepcion cuenta como mutacion");
        }

        // --- las ordenes de envio y recepcion
        igual(TR::sendCommand("p/d@lunes", ""), "zfs send 'p/d@lunes'",
              "orden: sin banderas");
        igual(TR::sendCommand("p/d@lunes", "-wR"), "zfs send -wR 'p/d@lunes'",
              "orden: con banderas");
        // El «-Fus» del receptor no es decorativo: la «s» es lo que hace que un corte deje
        // un envio EN SUSPENSO con su testigo en vez de basura. Sin ella no habria
        // reanudacion y cada corte obligaria a mandarlo todo otra vez.
        igual(TR::receiveCommand("t/respaldos/datos"), "zfs recv -Fus 't/respaldos/datos'",
              "orden: la recepcion lleva -Fus, con la «s» de suspenso");
        // Un nombre con comilla dentro no puede romper la orden. El escapado es el de
        // siempre en shell: cerrar la comilla, meter una entre dobles, y volver a abrir.
        igual(TR::sendCommand("p/d@ra\'ro", ""), "zfs send 'p/d@ra'\"'\"'ro'",
              "orden: la comilla del nombre no rompe la orden");


        // --- la version de OpenZFS que admite transferir
        //
        // Por debajo de 2.3.3 no. La regla es del proyecto, no de ZFS, y estaba escrita
        // dentro de la ventana. Lo que se fija es la FRONTERA y, sobre todo, que no saber la
        // version NO bloquea: no saberla es distinto de saber que es vieja, y bloquear por
        // no saber dejaria sin copiar a una maquina que quiza puede.
        comprobar(!TR::versionSupportsTransfer("2.3.2"), "version: 2.3.2 no");
        comprobar(TR::versionSupportsTransfer("2.3.3"), "version: 2.3.3 justo si");
        comprobar(TR::versionSupportsTransfer("2.3.4"), "version: y de ahi para arriba");
        comprobar(!TR::versionSupportsTransfer("2.2.99"), "version: 2.2.x no, por alta que sea");
        comprobar(TR::versionSupportsTransfer("2.4.0"), "version: 2.4 si");
        comprobar(TR::versionSupportsTransfer("3.0.0"), "version: la rama 3 no es «vieja»");
        // El sufijo de distribucion no dice nada del formato del flujo: se ignora.
        comprobar(TR::versionSupportsTransfer("2.3.3-1ubuntu2"), "version: con sufijo, igual");
        comprobar(!TR::versionSupportsTransfer("2.2.7-pve1"), "version: y la vieja con sufijo");
        // «2.3» sin el tercer numero es 2.3.0, que es menor que 2.3.3.
        comprobar(!TR::versionSupportsTransfer("2.3"), "version: «2.3» es 2.3.0");
        // No saberla no bloquea.
        comprobar(TR::versionSupportsTransfer(""), "version: vacia no bloquea");
        comprobar(TR::versionSupportsTransfer("zfswin-2.4.1rc14"),
                  "version: lo que no empieza por numero tampoco bloquea");

        // Y entra en el plan ANTES que el camino: da igual por donde vayan los bytes si el
        // formato del flujo no se entiende en el otro lado.
        TR::Endpoint viejo = ext("unibody", "t/copias", false, true, true);
        viejo.zfsVersion = "2.2.7";
        comprobar(TR::makePlan(snapOk, viejo, false).failure == TR::Failure::ZfsTooOld,
                  "transferencia: un extremo con ZFS viejo corta el plan");
        comprobar(TR::makePlan(snapOk, viejo, false).routes.empty(),
                  "transferencia: y no deja ningun camino");

        // --- las banderas de `zfs send`
        comprobar(TR::sendFlags({}).empty(), "banderas: sin ninguna, cadena vacia");
        igual(TR::sendFlags({true, false, false, false, true}), "-wR",
              "banderas: en el orden en que las escribe el programa");
        igual(TR::sendFlags({true, true, true, true, true}), "-wLecR", "banderas: las cinco");
        // Vacio y NO «-»: un guion suelto en medio del argv es algo que `zfs` no entiende.
        comprobar(TR::sendFlags({}) != "-", "banderas: el guion solo no se emite");

        // --- la direccion con la que el ORIGEN ve a este equipo
        //
        // Dos cosas que se aprendieron a base de fallar, y las dos se fijan aqui.
        igual(TR::sshClientAddress("192.168.1.40 54321 22\n"), "192.168.1.40",
              "sshclient: el primer campo es la direccion");
        // El recorte se hace en C++ y NO con `${SSH_CLIENT%% *}` en la orden: esa orden la
        // lanza el cliente, que puede ser Windows, y alli «%» es la expansion de cmd — se
        // comia parte del texto y devolvia una direccion con una letra de mas.
        igual(TR::sshClientAddress("10.0.0.1 1 2\n10.0.0.2 3 4\n"), "10.0.0.1",
              "sshclient: solo la primera linea");

        // **IPv6 CON ZONA.** sshd contesto `fe80::…%enp1s0f0` en la maquina de pruebas, y
        // una validacion de solo hexadecimal y puntos lo rechazaba: la copia se quedaba sin
        // direccion a la que volver y moria con «cannot connect to peer».
        igual(TR::sshClientAddress("fe80::d11d:24e3:5547:cbd6%enp1s0f0 54321 22"),
              "fe80::d11d:24e3:5547:cbd6%enp1s0f0", "sshclient: IPv6 con zona se admite");
        igual(TR::sshClientAddress("2001:db8::1 1 2"), "2001:db8::1",
              "sshclient: y IPv6 a secas");

        // Lo que no parece una direccion se descarta en vez de mandarse al otro extremo.
        igual(TR::sshClientAddress(""), "", "sshclient: sin salida, nada");
        igual(TR::sshClientAddress("\n"), "", "sshclient: una linea vacia tampoco");
        igual(TR::sshClientAddress("hola 1 2"), "",
              "sshclient: sin dos puntos ni punto no es una direccion");
        igual(TR::sshClientAddress("1.2.3.4;rm -rf / 1 2"), "",
              "sshclient: y un caracter que no toca lo descarta entero");

        // «-» es «no hay», no un testigo que se llama asi.
        comprobar(!TR::resumeToken("t/copias", "t/copias\t-\n").any(),
                  "transferencia: «-» es que no hay ninguno");
        comprobar(!TR::resumeToken("t/copias", "").any(),
                  "transferencia: y sin salida tampoco hay");
        // Que el dataset no salga NO significa que no haya nada a medias: significa que aun
        // no existe, que es lo normal en una copia nueva.
        comprobar(!TR::resumeToken("t/nuevo", "t/copias\t-\n").any(),
                  "transferencia: un destino que aun no existe no tiene testigo");
    }
}

void caso33() {
    // --- los permisos delegados: leer `zfs allow` y componer lo que los cambia
    //
    // El fixture es SALIDA REAL, capturada de un pool creado para esto con las cinco formas
    // que tiene el mandato: usuario, grupo, everyone, un conjunto y el alcance «solo los
    // descendientes». El formato parece facil hasta que se mira: el ALCANCE va en el TITULO
    // de la seccion y no en la linea, asi que perderlo significa conceder a los
    // descendientes lo que se queria conceder solo aqui.
    {
        namespace ZA = zfsmgr::base::zfsallow;
        const std::string real =
            "---- Permissions on wperm/d ------------------------------------------\n"
            "Permission sets:\n"
            "\t@basico hold,snapshot\n"
            "Descendent permissions:\n"
            "\tuser linarese destroy\n"
            "Local+Descendent permissions:\n"
            "\tuser root @basico\n"
            "\tuser linarese create,mount,snapshot\n"
            "\teveryone mount\n";
        const auto es = ZA::parse(real);
        comprobar(es.size() == 5, "zfsallow: las cinco entradas");

        comprobar(es[0].scope == ZA::Scope::Set && es[0].who == ZA::Who::Set,
                  "zfsallow: el conjunto");
        igual(es[0].name, "@basico", "zfsallow: con su nombre y su arroba");
        comprobar(es[0].permissions.size() == 2, "zfsallow: y sus dos permisos");

        // ESTA es la que importa: la linea dice «user linarese destroy» y no dice nada del
        // alcance. Sale del titulo de encima.
        comprobar(es[1].scope == ZA::Scope::Descendants,
                  "zfsallow: el alcance sale del TITULO de la seccion");
        igual(es[1].name, "linarese", "zfsallow: y el usuario de la linea");

        comprobar(es[2].scope == ZA::Scope::LocalAndDescendants,
                  "zfsallow: la seccion siguiente cambia el alcance");
        igual(es[2].permissions.at(0), "@basico",
              "zfsallow: un conjunto se concede como si fuera un permiso");
        comprobar(es[4].who == ZA::Who::Everyone && es[4].name.empty(),
                  "zfsallow: «everyone» no nombra a nadie");

        // Y el camino de vuelta: el argv que hay que ejecutar.
        const auto conceder = ZA::argvAllow(es[1], "wperm/d");
        igual(conceder.at(0), "allow", "zfsallow: la orden");
        comprobar(std::find(conceder.begin(), conceder.end(), "-d") != conceder.end(),
                  "zfsallow: «solo descendientes» lleva -d");
        comprobar(std::find(conceder.begin(), conceder.end(), "-u") != conceder.end(),
                  "zfsallow: y a un usuario, -u");
        igual(conceder.back(), "wperm/d", "zfsallow: el dataset al final");
        igual(ZA::argvUnallow(es[1], "wperm/d").at(0), "unallow",
              "zfsallow: retirar es la misma forma con otra orden");

        // «aqui y en los descendientes» va SIN bandera de alcance: es lo que hace `zfs
        // allow` por omision, y ponerle una lo estrecharia.
        const auto ambos = ZA::argvAllow(es[2], "wperm/d");
        comprobar(std::find(ambos.begin(), ambos.end(), "-l") == ambos.end()
                      && std::find(ambos.begin(), ambos.end(), "-d") == ambos.end(),
                  "zfsallow: el alcance de los dos no lleva bandera");

        // «everyone» no lleva nombre en el argv: el destinatario ES la bandera.
        const auto todos = ZA::argvAllow(es[4], "wperm/d");
        comprobar(std::find(todos.begin(), todos.end(), "-e") != todos.end(),
                  "zfsallow: everyone lleva -e");
        comprobar(std::find(todos.begin(), todos.end(), "everyone") == todos.end(),
                  "zfsallow: y NO repite la palabra como destinatario");

        // «Create time permissions» no nombra a nadie: su linea es SOLO la lista de
        // permisos. Sin ese caso se saltaba entera, y esos permisos —los que hereda quien
        // cree un descendiente— no salian por ninguna parte.
        const auto crear = ZA::parse("Create time permissions:\n\trollback,mount\n");
        comprobar(crear.size() == 1, "zfsallow: «al crear» se lee aunque no nombre a nadie");
        comprobar(crear.at(0).scope == ZA::Scope::OnCreate, "zfsallow: con su alcance");
        comprobar(crear.at(0).permissions.size() == 2, "zfsallow: y sus dos permisos");
        const auto argvCreate = ZA::argvAllow(crear.at(0), "p/d");
        comprobar(std::find(argvCreate.begin(), argvCreate.end(), "-c") != argvCreate.end(),
                  "zfsallow: y se concede con -c");
        comprobar(argvCreate.size() == 4, "zfsallow: sin destinatario: allow -c <perms> <ds>");

        // Los textos de ZFS, que son CONTRATO: el tsv y el json del interprete los llevan y
        // un guion puede estar comparandolos. Cambiarlos por algo mas legible lo romperia
        // sin avisar, asi que se fijan aqui.
        igual(ZA::zfsSectionTitle(ZA::Scope::LocalAndDescendants), "Local+Descendent permissions",
              "zfsallow: el titulo exacto de la seccion");
        igual(ZA::zfsSectionTitle(ZA::Scope::OnCreate), "Create time permissions",
              "zfsallow: y el de «al crear»");
        igual(ZA::zfsToken(ZA::Who::User), "user", "zfsallow: la palabra de zfs");
        igual(ZA::zfsToken(ZA::Who::Everyone), "everyone", "zfsallow: y la de everyone");
        // Y la vuelta y vuelta: lo que se lee de una seccion se vuelve a nombrar igual.
        for (const ZA::Scope a : {ZA::Scope::Local, ZA::Scope::Descendants,
                                    ZA::Scope::LocalAndDescendants, ZA::Scope::OnCreate,
                                    ZA::Scope::Set}) {
            const auto ida = ZA::parse(std::string(ZA::zfsSectionTitle(a)) + ":\n\tuser x lee\n");
            comprobar(!ida.empty() && ida.at(0).scope == a,
                      std::string("zfsallow: la seccion «") + ZA::zfsSectionTitle(a) + "» se reconoce");
        }

        // Un dataset sin nada delegado devuelve la lista vacia, y eso no es un error.
        comprobar(ZA::parse("").empty(), "zfsallow: sin permisos, lista vacia");
        comprobar(ZA::parse("---- Permissions on x ----\n").empty(),
                  "zfsallow: solo la cabecera tampoco es una entrada");
        // Y una linea que no se entiende se salta en vez de inventarse una entrada.
        comprobar(ZA::parse("Local permissions:\n\tvete a saber\n").empty(),
                  "zfsallow: lo que no se entiende no se inventa");
    }

    // Sincronizar NO es zfs send: compara FICHEROS sobre los puntos de montaje, y por
    // eso puede borrar en el destino. Lo que se fija aqui es cuando NO se puede, que es
    // lo que se pinta en gris.
    {
        namespace SY = zfsmgr::base::syncing;
        SY::Endpoint o;
        o.connection = "local"; o.object = "wa/uno";
        o.mounted = true; o.mountpoint = "/wa/uno"; o.hasDaemon = true;
        SY::Endpoint d = o;
        d.object = "wa/dos"; d.mountpoint = "/wa/dos";

        const SY::Plan ok = SY::makePlan(o, d);
        comprobar(ok.ok(), "sincronizar: dos datasets montados en la misma maquina");
        comprobar(ok.sourcePath == "/wa/uno" && ok.targetPath == "/wa/dos",
                  "sincronizar: y devuelve las dos rutas");

        // Entre maquinas SI se puede: va por el arbol por el socket entre daemons, que
        // no necesita rsync en ninguno de los dos lados.
        SY::Endpoint otraMaq = d; otraMaq.connection = "unibody";
        comprobar(SY::makePlan(o, otraMaq).ok(),
                  "sincronizar: entre maquinas si, por el arbol");
        // Y con un extremo Windows tambien, que es justo lo que ese mecanismo vino a
        // arreglar: por tar no habia ni borrado ni simulacion.
        SY::Endpoint winRemoto = d;
        winRemoto.connection = "oldlau";
        winRemoto.isWindows = true;
        // Con la ruta que de verdad se puede abrir en Windows. Comprobado en vivo: la
        // propiedad `mountpoint` de un dataset alli dice «/winpool/sa», y esa ruta NO
        // EXISTE para el sistema; la buena, con letra de unidad, sale de `zfs mount`.
        winRemoto.mountpoint = "Z:/sa";
        comprobar(SY::makePlan(o, winRemoto).ok(),
                  "sincronizar: con un extremo Windows entre maquinas, tambien");
        SY::Endpoint winMal = winRemoto;
        winMal.mountpoint = "/winpool/sa";
        comprobar(SY::makePlan(o, winMal).failure == SY::Failure::UnusablePath,
                  "sincronizar: una ruta POSIX en Windows no vale, aunque lo diga zfs list");
        comprobar(SY::isUsablePath("Z:/sa", true) && !SY::isUsablePath("Z:/sa", false),
                  "sincronizar: la letra de unidad solo vale en Windows");
        // Y dentro de UNA misma maquina Windows tambien, desde que ese caso va por el
        // arbol —el daemon conectandose consigo mismo— en vez de por rsync. Tener dos
        // caminos segun la plataforma dejaba uno de los dos sin probar la mitad de las
        // veces.
        SY::Endpoint win = d;
        win.isWindows = true;
        win.mountpoint = "Z:/dos";
        SY::Endpoint winO = o;
        winO.isWindows = true;
        winO.mountpoint = "Z:/uno";
        comprobar(SY::makePlan(winO, win).ok(),
                  "sincronizar: dentro de una misma maquina Windows, por el arbol");
        SY::Endpoint sinMontar = d; sinMontar.mounted = false;
        comprobar(SY::makePlan(o, sinMontar).failure == SY::Failure::TargetNotMounted,
                  "sincronizar: sin montar no hay nada que comparar");
        SY::Endpoint sinRuta = d; sinRuta.mountpoint = "none";
        comprobar(SY::makePlan(o, sinRuta).failure == SY::Failure::UnusablePath,
                  "sincronizar: «none» no es una ruta");
        SY::Endpoint instant = d; instant.object = "wa/dos@lunes";
        comprobar(SY::makePlan(o, instant).failure == SY::Failure::TargetIsNotDataset,
                  "sincronizar: no se sincroniza contra una instantanea");
        SY::Endpoint sinD = d; sinD.hasDaemon = false;
        comprobar(SY::makePlan(o, sinD).failure == SY::Failure::NoDaemon,
                  "sincronizar: hace falta el daemon");

        // La comprobacion barata NO mira montajes: es la que se usa al pintar, y mirar
        // montajes ahi costaba una consulta por dataset dibujado.
        SY::Endpoint desmontado = d; desmontado.mounted = false;
        comprobar(SY::check(o, desmontado) == SY::Failure::None_,
                  "sincronizar: la comprobacion barata no consulta montajes");

        comprobar(!SY::isUsablePath("none") && !SY::isUsablePath("legacy")
                      && !SY::isUsablePath("") && !SY::isUsablePath("relativa"),
                  "sincronizar: rutas que no sirven");
        comprobar(SY::isUsablePath("/wa/uno"), "sincronizar: una ruta absoluta si");

        // La carga del verbo tipado: base64 de un JSON con los flags delante.
        const std::string carga = SY::copyLocalPayload({{"/wa/uno", "/wa/dos"}}, true, true);
        comprobar(!carga.empty(), "sincronizar: la carga se construye");
        std::string claro;
        comprobar(zfsmgr::base::base64Decode(carga, claro),
                  "sincronizar: y es base64 valido");
        comprobar(claro.find("[\"1\",\"1\",\"/wa/uno\",\"/wa/dos\"]")
                      != std::string::npos,
                  "sincronizar: con los flags y el par en orden");
        comprobar(SY::copyLocalPayload({{"/wa/uno", "none"}}, false, false).empty(),
                  "sincronizar: una ruta mala no genera carga");
        comprobar(SY::copyLocalPayload({}, false, false).empty(),
                  "sincronizar: sin pares no hay carga");
    }
}

void caso34() {
#ifndef _WIN32  // the test server below uses POSIX sockets
    // --- una respuesta LENTA no se da por perdida
    //
    // El plazo de CONEXION no puede seguir siendo el plazo de LECTURA. `conecta()` lo pone
    // en el socket con SO_RCVTIMEO para acotar el connect, y ese valor se quedaba puesto:
    // para el daemon local vale como mucho 700 ms, asi que cualquier respuesta mas lenta se
    // daba por perdida con «el daemon no respondio», por muy alto que fuera el plazo
    // pedido —120 segundos en una mutacion—.
    //
    // No era teorico: `zpool sync` sobre un pool de 2,46 TB tarda 2,4 s y arrancar un scrub
    // otro tanto. La orden LLEGABA y el daemon la ejecutaba; lo que fallaba era recoger la
    // respuesta, asi que la accion se hacia y se contaba como error.
    //
    // Aqui se monta un servidor TLS de verdad que tarda A PROPOSITO mas que el plazo de
    // conexion. Solo lo pasa un cliente que distinga los dos plazos.
    {
        namespace TS = zfsmgr::base::tlsserver;
        namespace TC = zfsmgr::base;
        const std::string dir = "/tmp/zfsmgr-tls-lento";
        std::filesystem::remove_all(dir);
        std::filesystem::create_directories(dir);
        const std::string cert = dir + "/s.crt";
        const std::string clave = dir + "/s.key";
        const std::string certCli = dir + "/c.crt";
        const std::string claveCli = dir + "/c.key";
        std::string errC;
        comprobar(TS::writeSelfSignedPair(cert, clave, "localhost", true, "IP:127.0.0.1", errC),
                  "tls-lento: se emite el par del servidor");
        comprobar(TS::writeSelfSignedPair(certCli, claveCli, "cliente", false, std::string(),
                                            errC),
                  "tls-lento: y el del cliente, que el cliente exige tener");

        const int puerto = 47791;
        std::atomic<bool> vivo{true};
        std::atomic<bool> atendio{false};
        // El servidor tarda 1200 ms en contestar: cuatro veces el plazo de conexion que se
        // le pone abajo al cliente.
        // A one-connection TLS server, only for this test: it reads the request, waits 1200 ms
        // and answers. (It used to be the web client's HTTPS server, which is gone.)
        std::thread hilo([&] {
            SSL_CTX* ctx = SSL_CTX_new(TLS_server_method());
            const int escucha = ::socket(AF_INET, SOCK_STREAM, 0);
            int uno = 1;
            ::setsockopt(escucha, SOL_SOCKET, SO_REUSEADDR, &uno, sizeof(uno));
            sockaddr_in dir4{};
            dir4.sin_family = AF_INET;
            dir4.sin_port = htons(static_cast<unsigned short>(puerto));
            dir4.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
            if (ctx == nullptr || escucha < 0
                || SSL_CTX_use_certificate_file(ctx, cert.c_str(), SSL_FILETYPE_PEM) != 1
                || SSL_CTX_use_PrivateKey_file(ctx, clave.c_str(), SSL_FILETYPE_PEM) != 1
                || ::bind(escucha, reinterpret_cast<sockaddr*>(&dir4), sizeof(dir4)) != 0
                || ::listen(escucha, 1) != 0) {
                return;
            }
            const int cliente = ::accept(escucha, nullptr, nullptr);
            SSL* ssl = SSL_new(ctx);
            SSL_set_fd(ssl, cliente);
            if (SSL_accept(ssl) == 1) {
                std::string peticion;
                char buf[512];
                while (peticion.find("\r\n\r\n") == std::string::npos) {
                    const int n = SSL_read(ssl, buf, sizeof(buf));
                    if (n <= 0) {
                        break;
                    }
                    peticion.append(buf, static_cast<std::size_t>(n));
                }
                std::this_thread::sleep_for(std::chrono::milliseconds(1200));
                atendio = true;
                const std::string resp = "{\"rc\":0}\n";
                SSL_write(ssl, resp.data(), static_cast<int>(resp.size()));
            }
            SSL_shutdown(ssl);
            SSL_free(ssl);
            ::close(cliente);
            ::close(escucha);
            SSL_CTX_free(ctx);
        });
        // A que el socket este escuchando de verdad.
        std::this_thread::sleep_for(std::chrono::milliseconds(400));

        const auto leePem = [](const std::string& r) {
            std::ifstream f(r);
            std::ostringstream ss;
            ss << f.rdbuf();
            return ss.str();
        };
        const std::string pemCert = leePem(cert);
        TC::TlsClientConfig cfg;
        cfg.host = "127.0.0.1";
        cfg.port = static_cast<unsigned short>(puerto);
        cfg.serverCertPem = pemCert;
        cfg.clientCertPem = leePem(certCli);
        cfg.clientKeyPem = leePem(claveCli);
        cfg.connectTimeoutMs = 300;    // el que mataba la lectura
        cfg.ioTimeoutMs = 20000;       // el que de verdad manda
        std::string resp;
        std::string errT;
        const auto t0 = std::chrono::steady_clock::now();
        // The test server reads up to the blank line, so the request carries one. What is
        // measured is the TIMEOUT, not the protocol.
        const bool ok = TC::tlsRequestLine(cfg, "GET / HTTP/1.1\r\nHost: x\r\n\r\n", resp, errT);
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
        comprobar(ok, std::string("tls-lento: se espera la respuesta lenta (") + errT + ")");
        igual(resp, "{\"rc\":0}", "tls-lento: y llega entera");
        comprobar(ms > 1000, "tls-lento: se esperaron de verdad los 1200 ms, no se corto a los 300");

        // A machine that does not answer the connection gives up within connectTimeoutMs:
        // a blocking connect() was bounded only where SO_SNDTIMEO applies to it.
        {
            TC::TlsClientConfig nadie = cfg;
            nadie.host = "10.255.255.1";  // routed nowhere: the SYN gets no answer
            nadie.connectTimeoutMs = 800;
            std::string r2;
            std::string e2;
            const auto t1 = std::chrono::steady_clock::now();
            const bool ok2 = TC::tlsRequestLine(nadie, "{}\n", r2, e2);
            const auto ms2 = std::chrono::duration_cast<std::chrono::milliseconds>(
                                 std::chrono::steady_clock::now() - t1)
                                 .count();
            comprobar(!ok2 && ms2 < 2500,
                      "tls-plazo: una maquina que no contesta se abandona en su plazo ("
                          + std::to_string(ms2) + " ms)");
        }
        comprobar(atendio.load(), "tls-lento: el servidor llego a atender");

        vivo = false;
        hilo.join();
        std::filesystem::remove_all(dir);
    }
#endif
}

void caso35() {
    // --- el puerto local de un tunel nunca es uno de los NUESTROS
    //
    // El rango efimero de Linux es 32768-60999 e incluye el 47653 (daemon), asi que el
    // nucleo lo reparte como cualquier otro. Un `ssh -L` que se quedara con el se lo
    // quitaria al daemon, con un mensaje que no dice quien lo tiene.
    {
        bool salioUnoNuestro = false;
        int cuantos = 0;
        for (int i = 0; i < 200; ++i) {
            const std::uint16_t p = zfsmgr::base::reserveFreeLocalPort();
            if (p == 0) {
                continue;   // sin puertos libres en esta maquina: no es lo que se prueba
            }
            ++cuantos;
            if (p == 47653) {
                salioUnoNuestro = true;
            }
        }
        comprobar(cuantos > 0, "puertos: el sistema da puertos libres");
        comprobar(!salioUnoNuestro, "puertos: y NUNCA uno de los que este programa reserva");
    }
}

void caso36() {
    // --- qué propiedad se puede escribir encima
    //
    // Esta regla estaba TRES veces: `isDatasetPropertySupportedOnPlatform` duplicada letra
    // por letra en `mainwindow_dataset_props.cpp` y `mainwindow_dataset_tree.cpp`, y la de
    // editabilidad otras dos con nombres distintos —`isDatasetPropertyEditable` y
    // `...EditableInline`— y el mismo cuerpo. Las tres con Qt dentro.
    {
        namespace ZP = zfsmgr::base::zfsprops;
        igual(std::to_string(static_cast<int>(ZP::platformOf("FreeBSD 15", ""))),
              std::to_string(static_cast<int>(ZP::Platform::FreeBsd)), "zfsprops: FreeBSD");
        igual(std::to_string(static_cast<int>(ZP::platformOf("", "Darwin 24.0"))),
              std::to_string(static_cast<int>(ZP::Platform::MacOs)),
              "zfsprops: la linea de uname vale cuando el perfil no dice nada");
        igual(std::to_string(static_cast<int>(ZP::platformOf("", ""))),
              std::to_string(static_cast<int>(ZP::Platform::Other)),
              "zfsprops: sin datos, no se inventa una");

        // Lo que solo existe en un sistema. Ofrecerlo en otro es ofrecer un error.
        comprobar(ZP::isSupportedOn("jailed", ZP::Platform::FreeBsd), "zfsprops: jailed en FreeBSD");
        comprobar(!ZP::isSupportedOn("jailed", ZP::Platform::Linux), "zfsprops: y NO en Linux");
        comprobar(ZP::isSupportedOn("zoned", ZP::Platform::Linux), "zfsprops: zoned en Linux");
        comprobar(!ZP::isSupportedOn("zoned", ZP::Platform::FreeBsd), "zfsprops: y NO en FreeBSD");
        comprobar(!ZP::isSupportedOn("sharesmb", ZP::Platform::MacOs), "zfsprops: sharesmb no en macOS");
        comprobar(!ZP::isSupportedOn("vscan", ZP::Platform::Linux), "zfsprops: vscan en ningun sitio");

        const auto lin = ZP::Platform::Linux;
        comprobar(ZP::isInlineEditable("compression", "filesystem", "local", "off", lin),
                  "zfsprops: compression se escribe");
        comprobar(ZP::isInlineEditable("volsize", "volume", "local", "off", lin),
                  "zfsprops: volsize en un volumen");
        comprobar(!ZP::isInlineEditable("volsize", "filesystem", "local", "off", lin),
                  "zfsprops: pero NO en un sistema de ficheros");
        comprobar(ZP::isInlineEditable("quota", "filesystem", "local", "off", lin),
                  "zfsprops: quota en un sistema de ficheros");
        comprobar(!ZP::isInlineEditable("quota", "volume", "local", "off", lin),
                  "zfsprops: y NO en un volumen");

        // Los tres cortes que van ANTES de mirar la lista, y que son los que de verdad
        // evitan ofrecer una caja de edición que solo puede fallar.
        comprobar(!ZP::isInlineEditable("used", "filesystem", "-", "off", lin),
                  "zfsprops: origen «-» es calculada, no editable");
        comprobar(!ZP::isInlineEditable("compression", "filesystem", "local", "on", lin),
                  "zfsprops: lo que ZFS declara readonly no se toca");
        comprobar(!ZP::isInlineEditable("compression", "filesystem", "local", "yes", lin),
                  "zfsprops: y «yes» cuenta igual que «on»");
        comprobar(!ZP::isInlineEditable("jailed", "filesystem", "local", "off", lin),
                  "zfsprops: lo no soportado en la plataforma tampoco");

        // A una instantánea no se le cambia nada. Es de solo lectura por definición, y en
        // el árbol se seleccionan tanto como los datasets.
        comprobar(!ZP::isInlineEditable("compression", "snapshot", "local", "off", lin),
                  "zfsprops: a una instantanea no se le escribe");

        // Las del usuario SIEMPRE, porque ZFS no las interpreta — y ahí es donde este
        // programa guarda su programación.
        comprobar(ZP::isInlineEditable("org.zfsmgr:schedule-daily", "filesystem", "local", "off", lin),
                  "zfsprops: las propiedades de usuario se escriben");
        comprobar(ZP::isUserProperty("org.zfsmgr:schedule-daily"), "zfsprops: llevan dos puntos");
        comprobar(!ZP::isUserProperty("compression"), "zfsprops: y las de ZFS no");
        // Y SI se escriben en una instantánea, aunque las de ZFS no. No es un descuido de
        // la regla: se le preguntó a ZFS. `zfs set org.example.test:x=1 pool@s1` la acepta y
        // se lee de vuelta; `zfs set compression=zstd pool@s1` contesta «this property can
        // not be modified for snapshots». La regla dice exactamente eso.
        comprobar(ZP::isInlineEditable("org.zfsmgr:schedule-daily", "snapshot", "local", "off", lin),
                  "zfsprops: las de usuario SI se escriben en una instantanea");

        // Sin saber el tipo se admite lo de cualquiera de los dos, que es lo que hacía la
        // interfaz: es mejor ofrecerlo y que ZFS diga que no, a esconder lo que sí valía.
        comprobar(ZP::isInlineEditable("recordsize", "", "local", "off", lin),
                  "zfsprops: sin tipo, se admite lo de los dos");
        comprobar(!ZP::isInlineEditable("creation", "", "local", "off", lin),
                  "zfsprops: pero no lo que no esta en ninguna lista");
    }
}

void caso37() {
    // --- el guion que instala el daemon
    //
    // Estas 200 lineas vivian dentro de `src/cli/shell.cpp`, sueltas entre los fprintf del
    // interprete y sin una sola prueba: para verlas habia que instalar de verdad en una
    // maquina de cada sistema. Al bajarlas a la capa base se pueden mirar aqui.
    //
    // Lo que se fija es lo que distingue a un sistema de otro y lo que, de romperse, deja
    // una maquina que PARECE atendida: el gestor de servicios y la comprobacion posterior.
    {
        namespace DI = zfsmgr::base::daemoninstall;
        const std::string lin = DI::installScript("linux", "9.9.9.1", "7");
        const std::string mac = DI::installScript("macos", "9.9.9.1", "7");
        const std::string bsd = DI::installScript("freebsd", "9.9.9.1", "7");

        // Los tres despliegan el binario POR LA ENTRADA ESTANDAR y lo colocan con
        // `install -m 700`. Un `cp` dejaria los permisos del origen.
        for (const auto& par : {std::make_pair("linux", lin), std::make_pair("macos", mac),
                                std::make_pair("freebsd", bsd)}) {
            comprobar(par.second.find("cat > \"$tmp_bin\"") != std::string::npos,
                      std::string("daemoninstall: ") + par.first + " recibe el binario por stdin");
            comprobar(par.second.find("install -m 700") != std::string::npos,
                      std::string("daemoninstall: ") + par.first + " lo instala con 700");
            comprobar(par.second.find("9.9.9.1") != std::string::npos,
                      std::string("daemoninstall: ") + par.first + " escribe la version dada");
            comprobar(par.second.find("rm -f \"$tmp_bin\"") != std::string::npos,
                      std::string("daemoninstall: ") + par.first + " no deja el temporal");
        }

        // Cada uno con SU gestor de servicios, y ninguno con el de otro. Lo segundo es lo
        // que de verdad hay que comprobar: un `systemctl` colado en el guion de macOS
        // fallaria en silencio y dejaria el daemon instalado y parado.
        comprobar(lin.find("systemctl restart zfsmgr-agent.service") != std::string::npos,
                  "daemoninstall: linux arranca por systemd");
        comprobar(lin.find("launchctl") == std::string::npos
                      && lin.find("service zfsmgr_agent") == std::string::npos,
                  "daemoninstall: y NO usa launchctl ni rc.d");
        comprobar(mac.find("launchctl bootstrap system") != std::string::npos,
                  "daemoninstall: macos arranca por launchd");
        comprobar(mac.find("systemctl") == std::string::npos,
                  "daemoninstall: y NO usa systemctl");
        comprobar(bsd.find("service zfsmgr_agent start") != std::string::npos,
                  "daemoninstall: freebsd arranca por rc.d");
        comprobar(bsd.find("systemctl") == std::string::npos
                      && bsd.find("launchctl") == std::string::npos,
                  "daemoninstall: y NO usa systemctl ni launchctl");

        // Los tres COMPRUEBAN que sigue vivo despues de arrancarlo. Sin esto se instala,
        // el servicio muere y el cliente cree que la maquina esta atendida.
        comprobar(lin.find("systemctl enable") != std::string::npos,
                  "daemoninstall: linux lo deja habilitado para el proximo arranque");
        comprobar(mac.find("launchd did not leave the agent running after installing")
                      != std::string::npos,
                  "daemoninstall: macos falla si launchd no lo deja activo");
        comprobar(bsd.find("does not stay active after starting") != std::string::npos,
                  "daemoninstall: freebsd falla si no permanece activo");
        // Y FreeBSD mira las dependencias ANTES: sin OpenSSL el daemon no arranca y el
        // motivo real queda en un error del cargador que no dice que falta.
        comprobar(bsd.find("pkg install openssl") != std::string::npos,
                  "daemoninstall: freebsd dice que falta OpenSSL cuando falta");

        // Una plataforma desconocida cae a Linux y NO a un guion vacio: un guion vacio se
        // ejecutaria con exito sin instalar nada, que es la forma silenciosa de fallar.
        igual(DI::installScript("loquesea", "9.9.9.1", "7"), lin,
              "daemoninstall: lo desconocido cae al guion de Linux");

        // --- La configuración de un pool importable: qué dispositivos y en qué estado.
        {
            namespace H = zfsmgr::base::helpers;
            const std::string m1 =
                "  pool: m1\n"
                "    id: 12679178282877643634\n"
                " state: UNAVAIL\n"
                "status: The pool was last accessed by another system.\n"
                "action: The pool cannot be imported due to damaged devices or data.\n"
                "   see: https://openzfs.github.io/openzfs-docs/msg/ZFS-8000-EY\n"
                "config:\n"
                "\n"
                "\tm1                                      UNAVAIL  insufficient replicas\n"
                "\t  b9333c91-d88e-4b4f-918d-dc4b045925d5  UNAVAIL  corrupted data\n";
            const auto r = H::parseZpoolImportOutput(m1);
            comprobar(r.size() == 1, "importable: un pool");
            if (r.size() == 1) {
                igual(r[0].action, "The pool cannot be imported due to damaged devices or data.",
                      "importable: la accion");
                comprobar(r[0].devices.size() == 1, "importable: un dispositivo");
                if (!r[0].devices.empty()) {
                    igual(r[0].devices[0].name, "b9333c91-d88e-4b4f-918d-dc4b045925d5", "importable: su nombre");
                    igual(r[0].devices[0].state, "UNAVAIL", "importable: su estado");
                    igual(r[0].devices[0].detail, "corrupted data", "importable: el motivo");
                    comprobar(r[0].devices[0].leaf, "importable: es un disco");
                }
            }
            const std::string espejo =
                "   pool: tank\n     id: 1\n  state: ONLINE\n action: The pool can be imported.\n"
                " config:\n\n"
                "\ttank        ONLINE\n"
                "\t  mirror-0  ONLINE\n"
                "\t    sda1    ONLINE\n"
                "\t    sdb1    ONLINE\n"
                "\tlogs\n"
                "\t  sdc1      ONLINE\n"
                "\n"
                "   pool: otro\n     id: 2\n  state: ONLINE\n";
            const auto e2 = H::parseZpoolImportOutput(espejo);
            comprobar(e2.size() == 2, "importable: dos pools, el segundo tras la linea en blanco");
            if (!e2.empty()) {
                std::string hojas;
                for (const auto& d : e2[0].devices) {
                    if (d.leaf) hojas += d.name + " ";
                }
                igual(hojas, "sda1 sdb1 sdc1 ", "importable: las hojas, sin mirror-0 ni logs");
                comprobar(e2[0].devices.size() >= 3 && e2[0].devices[1].depth == 2,
                          "importable: sda1 va dentro del mirror");
            }
        }

        // --- La clave SSH que falta.
        {
            namespace H = zfsmgr::base::helpers;
            zfsmgr::base::ConnectionProfile p;
            p.connType = "SSH";
            std::string ruta;
            comprobar(!H::sshKeyMissing(p, ruta), "clave: sin ruta no falta nada (contrasena)");
            p.keyPath = "/User/nadie/.ssh/id_ed25519";
            comprobar(H::sshKeyMissing(p, ruta), "clave: una ruta que no existe falta");
            igual(ruta, "/User/nadie/.ssh/id_ed25519", "clave: y se dice cual");
            const std::string f = "/tmp/zfsmgr-clave-prueba-" + std::to_string(::getpid());
            std::ofstream(f) << "x";
            p.keyPath = f;
            comprobar(!H::sshKeyMissing(p, ruta), "clave: un fichero que existe no falta");
            p.keyPath = "/tmp";
            comprobar(H::sshKeyMissing(p, ruta), "clave: un directorio no es una clave");
            p.keyPath = "/no/existe";
            p.connType = "LOCAL";
            comprobar(!H::sshKeyMissing(p, ruta), "clave: una LOCAL no usa SSH");
            std::remove(f.c_str());
        }

        // --- El CLI de la otra maquina.
        //
        // La sonda: las tres respuestas posibles. Un CLI anterior a decir su huella se queda
        // sin `fullVersion`, que quien llama trata como «a actualizar».
        {
            const auto r = DI::readCliProbe(
                "ZFSMGR_CLI=/usr/local/bin/zfsmgr-cli\nZFSMGR_CLI_VER=zfsmgr-cli 0.99.3 (0.99.3.123456789)\n");
            comprobar(r.found && !r.isLink, "cli: encontrado y no es enlace");
            igual(r.path, "/usr/local/bin/zfsmgr-cli", "cli: la ruta");
            igual(r.fullVersion, "0.99.3.123456789", "cli: la huella entre parentesis");
            const auto viejo = DI::readCliProbe(
                "ZFSMGR_CLI=/usr/bin/zfsmgr-cli\nZFSMGR_CLI_VER=zfsmgr-cli 0.99.3\n");
            comprobar(viejo.found && viejo.fullVersion.empty(), "cli: uno viejo, sin huella");
            const auto enlace = DI::readCliProbe(
                "ZFSMGR_CLI_LINK=/usr/local/bin/zfsmgr-cli\nZFSMGR_CLI_VER=zfsmgr-cli 0.99.3 (x)\n");
            comprobar(enlace.found && enlace.isLink, "cli: el enlace del .app se reconoce");
            comprobar(!DI::readCliProbe("").found, "cli: sin respuesta no hay CLI");
        }
        // El guion coloca el binario por renombrado, deja catalogos, agentes y CLI junto a el,
        // y termina preguntandole la version al nuevo.
        {
            const std::string g = DI::cliInstallScript("/opt/x/bin/zfsmgr-cli");
            comprobar(g.find("bin='/opt/x/bin/zfsmgr-cli'") != std::string::npos, "cli: la ruta entrecomillada");
            comprobar(g.find("mv -f \"$bin.nuevo\" \"$bin\"") != std::string::npos, "cli: por renombrado");
            comprobar(g.find("/share/zfsmgr") != std::string::npos, "cli: share/zfsmgr al lado");
            comprobar(g.find("$share/cli/$k") != std::string::npos, "cli: los CLI de todas las plataformas");
            comprobar(g.rfind("version") == g.size() - 7, "cli: termina con version");
        }
        // El tar: el del sistema lo lee y saca lo mismo que entro, con su ruta.
        {
            const std::string dir = "/tmp/zfsmgr-tar-prueba-" + std::to_string(::getpid());
            std::system(("rm -rf " + dir + " && mkdir -p " + dir + "/src " + dir + "/out").c_str());
            {
                std::ofstream(dir + "/src/a.bin", std::ios::binary) << std::string("hola\0mundo", 10);
                std::ofstream(dir + "/src/vacio.json");
                std::string grande(1300, 'x');
                std::ofstream(dir + "/src/g.bin", std::ios::binary) << grande;
            }
            std::string err;
            const std::string tar = DI::tarArchive({{"bin/zfsmgr-cli", dir + "/src/a.bin"},
                                                    {"i18n/vacio.json", dir + "/src/vacio.json"},
                                                    {"agents/linux-x86_64/zfsmgr_agent", dir + "/src/g.bin"}},
                                                   err);
            comprobar(!tar.empty() && err.empty(), "tar: se arma", err);
            comprobar(tar.size() % 512 == 0, "tar: bloques de 512");
            std::ofstream(dir + "/k.tar", std::ios::binary) << tar;
            const int rc = std::system(("tar -xf " + dir + "/k.tar -C " + dir + "/out 2>/dev/null").c_str());
            comprobar(rc == 0, "tar: el tar del sistema lo extrae");
            const auto lee = [](const std::string& f) {
                std::ifstream in(f, std::ios::binary);
                return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
            };
            igual(lee(dir + "/out/bin/zfsmgr-cli"), std::string("hola\0mundo", 10), "tar: binario con NUL intacto");
            igual(lee(dir + "/out/agents/linux-x86_64/zfsmgr_agent"), std::string(1300, 'x'), "tar: mas de un bloque");
            comprobar(std::filesystem::exists(dir + "/out/i18n/vacio.json"), "tar: un fichero vacio tambien va");
            std::string err2;
            comprobar(DI::tarArchive({{std::string(120, 'n'), dir + "/src/a.bin"}}, err2).empty() && !err2.empty(),
                      "tar: un nombre que no cabe se rechaza");
            std::system(("rm -rf " + dir).c_str());
        }

        // La plataforma sale del perfil, sin preguntarle a la maquina.
        zfsmgr::base::ConnectionProfile perfilMac;
        perfilMac.osType = "macOS 15";
        igual(DI::platformOf(perfilMac), "macos", "daemoninstall: macOS por el osType");
        perfilMac.osType = "Darwin";
        igual(DI::platformOf(perfilMac), "macos", "daemoninstall: y Darwin tambien");
        perfilMac.osType = "FreeBSD 15";
        igual(DI::platformOf(perfilMac), "freebsd", "daemoninstall: FreeBSD");
        perfilMac.osType = "Ubuntu 24.04";
        igual(DI::platformOf(perfilMac), "linux", "daemoninstall: y lo demas es linux");
        perfilMac.osType.clear();
        igual(DI::platformOf(perfilMac), "linux", "daemoninstall: sin osType, linux");

        // El fallo es un TIPO y cada valor tiene su texto: un `bool` obligaba a adivinar
        // entre «no hay binario» —que se arregla compilando— y «la maquina lo rechazo».
        comprobar(DI::labelOf(DI::Failure::UnreadableBinary)
                      != DI::labelOf(DI::Failure::InstallFailed),
                  "daemoninstall: los motivos de fallo no se confunden");

        // Y un binario que no existe se para ANTES de tocar la maquina.
        zfsmgr::base::TransportSession sesionVacia;
        zfsmgr::base::ConnectionProfile local;
        local.name = "Local";
        const DI::Result sinBin =
            DI::install(sesionVacia, local, "/no/existe/este/agente", {}, false);
        comprobar(sinBin.fallo == DI::Failure::UnreadableBinary,
                  "daemoninstall: sin binario no se toca la maquina");
    }
}

void caso38() {
    // --- guardar un perfil: cifrado, y el TLS segun cambie o no el EXTREMO
    //
    // Esta ultima parte es la que el interprete no tenia: escribia el perfil tal cual, asi
    // que un `edit` que cambiara el host se quedaba con el certificado fijado del host
    // VIEJO. Fiarse de un certificado que no corresponde a la maquina con la que se habla
    // es justo lo que el fijado existe para impedir.
    {
        namespace ST = zfsmgr::base::store;
        const std::string dirG = "/tmp/zfsmgr-base-test-guardar";
        std::filesystem::remove_all(dirG);
        const std::string maestra = "m";

        zfsmgr::base::ConnectionProfile p;
        p.id = "unibody"; p.name = "Unibody"; p.connType = "SSH";
        p.host = "unib.local"; p.port = 22; p.username = "linarese";
        p.password = "secreta";
        p.daemonTlsServerCertPem = "CERT-DE-UNIB";
        ST::Warning av;
        comprobar(ST::saveProfile(dirG, p, maestra, av) && av.empty(), "guardar: escribe el perfil");

        // La contrasena queda CIFRADA en disco, nunca en claro.
        auto leido = ST::readConfig(dirG, av);
        const zfsmgr::base::json::Value& c0 = leido["connections"].toArray().at(0);
        comprobar(zfsmgr::base::SecretCipher::isEncrypted(c0["password"].toString()),
                  "guardar: la contrasena va cifrada");
        // El material TLS NO va en config.json: vive en el almacen de confianza, que es un
        // fichero aparte para separarlo del secreto de acceso. Y ahi va cifrado tambien.
        comprobar(!c0.contains("daemon_tls_server_cert_pem")
                      || c0["daemon_tls_server_cert_pem"].toString().empty(),
                  "guardar: el TLS no se escribe en config.json");
        auto leidoTrust = ST::readTrustStore(dirG, av);
        comprobar(leidoTrust["connections"].toArray().size() == 1,
                  "guardar: la entrada va al almacen de confianza");
        comprobar(zfsmgr::base::SecretCipher::isEncrypted(
                      leidoTrust["connections"].toArray().at(0)["daemon_tls_server_cert_pem"].toString()),
                  "guardar: y alli el material TLS va cifrado");

        // Guardar OTRA VEZ sin material TLS, con el mismo extremo: se conserva el que habia.
        zfsmgr::base::ConnectionProfile igualExtremo = p;
        igualExtremo.daemonTlsServerCertPem.clear();
        comprobar(ST::saveProfile(dirG, igualExtremo, maestra, av), "guardar: segunda vez");
        leidoTrust = ST::readTrustStore(dirG, av);
        zfsmgr::base::ConnectionProfile tras = zfsmgr::base::connjson::connectionFromJson(
            leidoTrust["connections"].toArray().at(0), std::string());
        ST::Warnings avisos;
        zfsmgr::base::connjson::openSecrets(tras, maestra, avisos);
        igual(tras.daemonTlsServerCertPem, "CERT-DE-UNIB",
              "guardar: mismo extremo, se conserva el TLS que ya habia");

        // The same secrets saved again keep their ciphertext: encrypting draws a new salt, and a
        // changed file is a new network revision for nothing.
        {
            const auto cifrados = [&]() {
                ST::Warning a2;
                const auto cfg = ST::readConfig(dirG, a2)["connections"].toArray().at(0);
                const auto tr = ST::readTrustStore(dirG, a2)["connections"].toArray().at(0);
                return cfg["password"].toString() + "|"
                       + tr["daemon_tls_server_cert_pem"].toString();
            };
            const std::string antes = cifrados();
            comprobar(ST::saveProfile(dirG, p, maestra, av), "guardar: lo mismo otra vez");
            igual(cifrados(), antes, "guardar: lo mismo otra vez no cambia el cifrado");
            comprobar(ST::saveTlsToStore(dirG, p, maestra, av), "guardar: el mismo TLS otra vez");
            igual(cifrados(), antes, "guardar: el mismo TLS otra vez no cambia el cifrado");
            zfsmgr::base::ConnectionProfile otraClave = p;
            otraClave.password = "otra";
            comprobar(ST::saveProfile(dirG, otraClave, maestra, av), "guardar: otra contrasena");
            comprobar(cifrados() != antes, "guardar: otra contrasena si cambia el cifrado");
            comprobar(ST::saveProfile(dirG, p, maestra, av), "guardar: la de antes otra vez");
        }

        // Y cambiando el HOST: el certificado del sitio anterior NO viaja.
        zfsmgr::base::ConnectionProfile otroHost = p;
        otroHost.host = "otra.local";
        otroHost.daemonTlsServerCertPem.clear();
        comprobar(ST::saveProfile(dirG, otroHost, maestra, av), "guardar: con otro host");
        leidoTrust = ST::readTrustStore(dirG, av);
        comprobar(leidoTrust["connections"].toArray().empty(),
                  "guardar: cambiar de host SUELTA el certificado fijado del anterior");

        // Sin maestra no se escribe en claro: se dice y se para.
        zfsmgr::base::ConnectionProfile sinM;
        sinM.id = "otra"; sinM.name = "Otra"; sinM.connType = "SSH";
        sinM.host = "h"; sinM.username = "u"; sinM.password = "en-claro";
        comprobar(!ST::saveProfile(dirG, sinM, "", av), "guardar: sin maestra no se guarda");
        comprobar(av.reason == ST::Reason::MasterPasswordRequiredToEncrypt, "guardar: y lo dice");
        igual(av.connection, "Otra", "guardar: diciendo de que conexion");

        // --- Cifrar lo que quedo en claro.
        {
            const std::string dirC = "/tmp/zfsmgr-base-test-cifrar";
            std::filesystem::remove_all(dirC);
            namespace J2 = zfsmgr::base::json;
            J2::Value conexion;
            conexion.set("id", J2::Value(std::string("x")));
            conexion.set("name", J2::Value(std::string("X")));
            conexion.set("password", J2::Value(std::string("EN-CLARO")));
            J2::Value cfg2;
            cfg2.set("connections", J2::Value(J2::Array{conexion}));
            ST::Warning av2;
            comprobar(ST::writeConfig(dirC, cfg2, av2), "cifrar: config con un secreto en claro");
            comprobar(ST::encryptWhatIsMissing(dirC, "m", av2) && av2.empty(), "cifrar: se cifra");
            auto tras2 = ST::readConfig(dirC, av2);
            const std::string guardado2 = tras2["connections"].toArray().at(0)["password"].toString();
            comprobar(zfsmgr::base::SecretCipher::isEncrypted(guardado2), "cifrar: ya no esta en claro");
            std::string claro2;
            std::string err2;
            comprobar(zfsmgr::base::SecretCipher::decryptEncv1(guardado2, "m", claro2, err2)
                          && claro2 == "EN-CLARO",
                      "cifrar: y sigue siendo el mismo valor");
            // Lo ya cifrado NO se toca: no se sabe con que clave esta.
            comprobar(ST::encryptWhatIsMissing(dirC, "otra", av2), "cifrar: segunda pasada con otra clave");
            auto tras3 = ST::readConfig(dirC, av2);
            igual(tras3["connections"].toArray().at(0)["password"].toString(), guardado2,
                  "cifrar: lo ya cifrado se deja como esta");
            comprobar(!ST::encryptWhatIsMissing(dirC, "", av2), "cifrar: sin maestra no se hace nada");
            comprobar(av2.reason == ST::Reason::MasterPasswordRequired, "cifrar: y se dice por que");
            std::filesystem::remove_all(dirC);
        }

        // --- Delete: de los DOS ficheros, o la conexion RESUCITA.
        //
        // Desde que una entrada huerfana del almacen se convierte en conexion, dejar la
        // suya atras no es suciedad: es que vuelve a la lista en el siguiente arranque.
        // Medido en el interprete antes de arreglarlo, con «oldlau».
        {
            zfsmgr::base::ConnectionProfile conTls;
            conTls.id = "paraborrar"; conTls.name = "ParaBorrar"; conTls.connType = "SSH";
            conTls.host = "h"; conTls.username = "u";
            conTls.daemonTlsServerCertPem = "CERT";
            comprobar(ST::saveProfile(dirG, conTls, maestra, av), "borrar: se prepara con TLS");
            auto t = ST::readTrustStore(dirG, av);
            bool estaEnElAlmacen = false;
            for (const auto& v : t["connections"].toArray()) {
                if (v["id"].toString() == "paraborrar") estaEnElAlmacen = true;
            }
            comprobar(estaEnElAlmacen, "borrar: y esta en el almacen");

            comprobar(ST::deleteProfile(dirG, "paraborrar", av), "borrar: se borra");
            auto cfgTrasBorrar = ST::readConfig(dirG, av);
            for (const auto& v : cfgTrasBorrar["connections"].toArray()) {
                comprobar(v["id"].toString() != "paraborrar", "borrar: fuera de config.json");
            }
            t = ST::readTrustStore(dirG, av);
            for (const auto& v : t["connections"].toArray()) {
                comprobar(v["id"].toString() != "paraborrar",
                          "borrar: y FUERA del almacen, o resucitaria");
            }
            // Y borrar una que no esta se dice, no se calla.
            comprobar(!ST::deleteProfile(dirG, "no-existe", av), "borrar: una que no esta falla");
            comprobar(av.reason == ST::Reason::ConnectionNotSaved, "borrar: con su motivo");
            comprobar(!ST::deleteProfile(dirG, "  ", av), "borrar: sin identificador tampoco");
            comprobar(av.reason == ST::Reason::EmptyId, "borrar: y ese motivo es otro");
        }

        // Un perfil sin identificador no se guarda: sustituirlo o anadirlo seria adivinar.
        zfsmgr::base::ConnectionProfile sinId;
        sinId.name = "X";
        comprobar(!ST::saveProfile(dirG, sinId, maestra, av), "guardar: sin id no se guarda");
        comprobar(av.reason == ST::Reason::EmptyId, "guardar: con su motivo");
        std::filesystem::remove_all(dirG);
    }
}

void caso39() {
    // --- varios procesos sobre los mismos ficheros
    //
    // Dos `zfsmgr-cli` —o uno y la interfaz— comparten config.json. Antes se escribía en el
    // sitio y sin cerrojo: quien leía a la vez lo encontraba a medias, dos cambios
    // simultáneos perdían uno, y tras cambiar la maestra en uno el otro seguía cifrando con
    // la vieja.
    {
        namespace ST = zfsmgr::base::store;
        namespace CJ = zfsmgr::base::connjson;
        const std::string dirC = "/tmp/zfsmgr-base-test-concurrencia";
        std::filesystem::remove_all(dirC);
        const std::string maestra = "m";
        ST::Warning av;
        zfsmgr::base::ConnectionProfile p;
        p.id = "uno"; p.name = "Uno"; p.connType = "SSH";
        p.host = "uno.local"; p.port = 22; p.username = "u"; p.password = "secreta";
        comprobar(ST::saveProfile(dirC, p, maestra, av), "concurrencia: se prepara");

        // Escritura atómica: no queda ningún temporal, y el permiso sigue siendo del dueño.
        bool temporal = false;
        for (const auto& f : std::filesystem::directory_iterator(dirC)) {
            temporal = temporal || f.path().filename().string().find(".tmp-") != std::string::npos;
        }
        comprobar(!temporal, "concurrencia: la escritura no deja temporales");
#ifndef _WIN32
        const auto permisos = std::filesystem::status(dirC + "/config.json").permissions();
        comprobar((permisos & (std::filesystem::perms::group_all | std::filesystem::perms::others_all))
                      == std::filesystem::perms::none,
                  "concurrencia: config.json sigue siendo solo del dueño");
#endif

        // Una maestra que ya no abre el fichero —otro proceso la cambió— no escribe nada.
        const auto contenido = [&]() {
            std::ifstream f(dirC + "/config.json", std::ios::binary);
            return std::string((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        };
        const std::string antes = contenido();
        zfsmgr::base::ConnectionProfile otro = p;
        otro.id = "otro"; otro.name = "Otro"; otro.password = "x";
        comprobar(!ST::saveProfile(dirC, otro, "la-vieja", av),
                  "concurrencia: con la maestra de antes no se guarda");
        comprobar(av.reason == ST::Reason::MasterChangedElsewhere,
                  "concurrencia: y dice que se cambió en otro sitio");
        igual(contenido(), antes, "concurrencia: el fichero no se toca");
        zfsmgr::base::ConnectionProfile conTls = p;
        conTls.daemonTlsServerCertPem = "CERT";
        comprobar(!ST::saveTlsToStore(dirC, conTls, "la-vieja", av)
                      && av.reason == ST::Reason::MasterChangedElsewhere,
                  "concurrencia: tampoco el material TLS");

        // Reentrante: quien ya tiene el cerrojo puede guardar sin bloquearse a sí mismo.
        {
            const ST::ConfigLock a(dirC);
            const ST::ConfigLock b(dirC);
            comprobar(a.held() && b.held(), "concurrencia: el cerrojo es reentrante");
            comprobar(ST::saveProfile(dirC, otro, maestra, av),
                      "concurrencia: y dentro se puede guardar");
        }

        // Entre procesos: mientras éste lo tiene, otro no puede tomarlo. Con `fork`, así que
        // solo fuera de Windows; allí el cerrojo es LockFileEx y esto no lo comprueba.
#ifndef _WIN32
        const auto otroLoConsigue = [&]() {
            const pid_t hijo = fork();
            if (hijo == 0) {
                const int fd = ::open((dirC + "/.config.lock").c_str(), O_RDWR);
                _exit(fd >= 0 && ::flock(fd, LOCK_EX | LOCK_NB) == 0 ? 0 : 1);
            }
            int estado = 0;
            waitpid(hijo, &estado, 0);
            return WIFEXITED(estado) && WEXITSTATUS(estado) == 0;
        };
        {
            const ST::ConfigLock a(dirC);
            comprobar(!otroLoConsigue(), "concurrencia: otro proceso espera mientras se tiene");
        }
        comprobar(otroLoConsigue(), "concurrencia: y lo consigue al soltarlo");

        // Lo que de verdad importaba: dos cambios a la vez no pierden ninguno. El padre lee,
        // deja que el hijo intente guardar, espera y escribe lo leído más lo suyo. Sin
        // cerrojo, lo que guardó el hijo en medio desaparecía.
        int tubo[2];
        comprobar(pipe(tubo) == 0, "concurrencia: tubería");
        const pid_t hijo = fork();
        if (hijo == 0) {
            close(tubo[1]);
            char c = 0;
            (void)!read(tubo[0], &c, 1);
            zfsmgr::base::ConnectionProfile delHijo = p;
            delHijo.id = "hijo"; delHijo.name = "Hijo";
            ST::Warning w;
            _exit(ST::saveProfile(dirC, delHijo, maestra, w) ? 0 : 1);
        }
        close(tubo[0]);
        {
            const ST::ConfigLock cerrojo(dirC);
            json::Value raiz = ST::readConfig(dirC, av);
            (void)!write(tubo[1], "y", 1);
            std::this_thread::sleep_for(std::chrono::milliseconds(400));
            json::Array conns = raiz["connections"].toArray();
            zfsmgr::base::ConnectionProfile delPadre = p;
            delPadre.id = "padre"; delPadre.name = "Padre"; delPadre.password.clear();
            conns.push_back(CJ::connectionToJson(delPadre, std::string()));
            raiz.set("connections", json::Value(conns));
            comprobar(ST::writeConfig(dirC, raiz, av), "concurrencia: el padre escribe");
        }
        close(tubo[1]);
        int estado = 0;
        waitpid(hijo, &estado, 0);
        comprobar(WIFEXITED(estado) && WEXITSTATUS(estado) == 0, "concurrencia: el hijo guarda");
        bool hayPadre = false;
        bool hayHijo = false;
        for (const json::Value& v : ST::readConfig(dirC, av)["connections"].toArray()) {
            const std::string id = v["id"].toString();
            hayPadre = hayPadre || id == "padre";
            hayHijo = hayHijo || id == "hijo";
        }
        comprobar(hayPadre && hayHijo, "concurrencia: los dos cambios están, ninguno se perdió");
#endif
        std::filesystem::remove_all(dirC);
    }
}

void caso40() {
    // --- versiones del agente
    //
    // Estaban solo en la interfaz, y el interprete comparaba con `!=`: un agente MAS NUEVO
    // que el cliente salia marcado igual que uno anticuado. Aqui se fija el orden.
    {
        namespace AV = zfsmgr::base::agentversion;
        comprobar(AV::compare("0.93.1.598479612", "0.93.1.598479612") == 0, "av: iguales");
        comprobar(AV::compare("0.92.0.598479612", "0.93.1.598479612") < 0, "av: 0.92 va antes que 0.93");
        comprobar(AV::compare("0.93.2.100000000", "0.93.1.999999999") > 0,
                  "av: manda el parche, no el sufijo de esquema");
        comprobar(AV::compare("0.93.0.111111111", "0.93.0.222222222") < 0,
                  "av: a igual version, ordena el sufijo");
        // Un candidato va ANTES que su final, que es lo que uno espera y lo contrario de
        // lo que sale al comparar como texto («0.93.0rc1» > «0.93.0» alfabeticamente).
        comprobar(AV::compare("0.93.0rc1", "0.93.0") < 0, "av: un rc va antes que su final");
        comprobar(AV::compare("0.93.0rc1", "0.93.0rc2") < 0, "av: y entre rc, por numero");
        // Lo que no tiene forma de version se compara como texto: no es correcto, pero es
        // predecible, y no debe hacer creer que dos cosas raras son iguales.
        comprobar(AV::compare("no-es-version", "tampoco") != 0, "av: lo informe no se declara igual");
        // Qué hacer con un agente instalado. El cuarto número es una HUELLA: otra compilación
        // de la misma versión hay que actualizarla, sea la huella mayor o menor.
        using V = AV::Verdict;
        comprobar(AV::verdictFor("0.99.3.589042275", "0.99.3.589042275") == V::UpToDate,
                  "av: la misma, al dia");
        comprobar(AV::verdictFor("0.99.3.999999999", "0.99.3.111111111") == V::Update,
                  "av: misma version con huella MAYOR: se actualiza, no va por delante");
        comprobar(AV::verdictFor("0.99.3.111111111", "0.99.3.999999999") == V::Update,
                  "av: misma version con huella menor: se actualiza");
        comprobar(AV::verdictFor("0.99.2.999999999", "0.99.3.111111111") == V::Update,
                  "av: version anterior: se actualiza");
        comprobar(AV::verdictFor("1.0.0.111111111", "0.99.3.999999999") == V::Ahead,
                  "av: version posterior: va por delante, no se rebaja");
        comprobar(AV::verdictFor("1.0.0rc1.111111111", "1.0.0.111111111") == V::Update,
                  "av: un rc instalado se actualiza a su final");
    }
}

void caso41() {
    // --- ficheros del almacen y motivos tipificados
    {
        namespace ST = zfsmgr::base::store;
        const std::string dir = "/tmp/zfsmgr-base-test-store";
        std::filesystem::remove_all(dir);

        // Que el fichero NO exista es el primer arranque, no un aviso.
        ST::Warning a;
        const auto vacio = ST::readConfig(dir, a);
        comprobar(a.empty(), "un config.json inexistente NO produce aviso");
        comprobar(vacio.isObject() && vacio.toObject().empty(), "y devuelve un objeto vacio");

        // Escribir crea el directorio y deja el fichero solo para el dueno.
        zfsmgr::base::json::Value root;
        root.set("app", zfsmgr::base::json::Value(zfsmgr::base::json::Object{}));
        comprobar(ST::writeConfig(dir, root, a) && a.empty(), "escribe config.json");
        comprobar(std::filesystem::exists(ST::configPath(dir)), "el fichero esta ahi");
#ifndef _WIN32
        const auto permisos = std::filesystem::status(ST::configPath(dir)).permissions();
        comprobar((permisos & std::filesystem::perms::group_all) == std::filesystem::perms::none
                      && (permisos & std::filesystem::perms::others_all) == std::filesystem::perms::none,
                  "config.json queda SOLO para el dueno");
#endif
        // Ida y vuelta.
        const auto leido = ST::readConfig(dir, a);
        comprobar(a.empty() && leido.contains("app"), "se relee lo escrito");

        // Un fichero corrupto tiene que dar motivo, no una configuracion a medias.
        {
            std::ofstream f(ST::configPath(dir), std::ios::trunc);
            f << "{esto no es json";
        }
        const auto malo = ST::readConfig(dir, a);
        comprobar(a.reason == ST::Reason::ConfigNotValid, "un config.json corrupto da motivo");
        comprobar(!a.detail.empty(), "y explica por que");
        comprobar(malo.toObject().empty(), "sin devolver nada a medias");

        // --- Rotar la clave maestra.
        //
        // Lo que importa no es que la orden diga que si, sino que DESPUES abra todo con la
        // nueva y nada con la vieja. Un fallo a medias aqui deja la configuracion medio
        // cifrada, y eso no se nota hasta el arranque siguiente.
        {
            const std::string dirRot = "/tmp/zfsmgr-base-test-rotar";
            std::filesystem::remove_all(dirRot);
            namespace J = zfsmgr::base::json;
            using zfsmgr::base::SecretCipher;

            const std::string vieja = "clave-vieja";
            const std::string nueva = "clave-nueva";
            std::string pwCifrada;
            std::string keyCifrada;
            std::string err;
            comprobar(SecretCipher::encryptEncv1("secreto-de-la-conexion", vieja, pwCifrada, err),
                      "rotar: se prepara una contrasena cifrada con la vieja");
            comprobar(SecretCipher::encryptEncv1("-----BEGIN KEY-----", vieja, keyCifrada, err),
                      "rotar: y una clave TLS cifrada con la vieja");

            J::Value conexion;
            conexion.set("id", J::Value(std::string("unibody")));
            conexion.set("name", J::Value(std::string("Unibody")));
            conexion.set("password", J::Value(pwCifrada));
            conexion.set("daemon_tls_client_key_pem", J::Value(keyCifrada));
            J::Value cfg;
            cfg.set("connections", J::Value(J::Array{conexion}));
            ST::Warning av;
            comprobar(ST::writeConfig(dirRot, cfg, av), "rotar: config de partida");
            J::Value trustConn;
            trustConn.set("id", J::Value(std::string("unibody")));
            trustConn.set("daemon_tls_client_key_pem", J::Value(keyCifrada));
            J::Value trust;
            trust.set("connections", J::Value(J::Array{trustConn}));
            comprobar(ST::writeTrustStore(dirRot, trust, av), "rotar: trust-store de partida");

            std::string copia;
            comprobar(ST::rotateMasterKey(dirRot, vieja, nueva, copia, av) && av.empty(),
                      "rotar: la rotacion va bien");
            igual(copia, ".antes-de-rotar", "rotar: dice con que sufijo dejo la copia");
            comprobar(std::filesystem::exists(ST::configPath(dirRot) + copia),
                      "rotar: la copia de config.json esta ahi");
            comprobar(std::filesystem::exists(ST::trustStorePath(dirRot) + copia),
                      "rotar: y la del trust-store");

            const auto cfgTras = ST::readConfig(dirRot, av);
            const J::Value& c0 = cfgTras["connections"].toArray().at(0);
            std::string claro;
            comprobar(SecretCipher::decryptEncv1(c0["password"].toString(), nueva, claro, err),
                      "rotar: la contrasena abre con la NUEVA");
            igual(claro, "secreto-de-la-conexion", "rotar: y es la de antes, no otra");
            comprobar(!SecretCipher::decryptEncv1(c0["password"].toString(), vieja, claro, err),
                      "rotar: y ya NO abre con la vieja");
            comprobar(SecretCipher::decryptEncv1(c0["daemon_tls_client_key_pem"].toString(), nueva, claro, err),
                      "rotar: el material TLS de config tambien se rotó");
            const auto trustTras = ST::readTrustStore(dirRot, av);
            const J::Value& t0 = trustTras["connections"].toArray().at(0);
            comprobar(SecretCipher::decryptEncv1(t0["daemon_tls_client_key_pem"].toString(), nueva, claro, err),
                      "rotar: y el del almacen de confianza, que es el que se olvida");
            igual(claro, "-----BEGIN KEY-----", "rotar: intacto");

            // La maestra se comprueba contra TODO lo cifrado, no contra el primer campo.
            //
            // El caso que lo obliga: una configuracion A MEDIO ROTAR, con unos campos en la
            // clave nueva y otros en la vieja. Mirando solo el primero, la clave nueva
            // parece buena y el programa arranca con la mitad de los secretos cerrados.
            comprobar(ST::hasSomethingEncrypted(dirRot), "maestra: detecta que hay campos cifrados");
            ST::Warning avAbre;
            comprobar(ST::masterOpensEverything(dirRot, nueva, avAbre) && avAbre.empty(),
                      "maestra: la nueva abre todo lo que hay");
            comprobar(!ST::masterOpensEverything(dirRot, vieja, avAbre),
                      "maestra: la vieja ya no");
            comprobar(avAbre.reason == ST::Reason::CannotDecrypt, "maestra: con su motivo");
            {
                // Se ensucia UN campo del trust-store con la clave vieja: el primero de
                // config sigue abriendo con la nueva, asi que solo recorriendolo todo se ve.
                std::string aMedias;
                std::string errM;
                comprobar(SecretCipher::encryptEncv1("x", vieja, aMedias, errM), "maestra: se prepara el medio rotado");
                J::Value tr = ST::readTrustStore(dirRot, av);
                J::Array conns;
                for (const J::Value& c : tr["connections"].toArray()) {
                    J::Value copia = c;
                    copia.set("daemon_tls_server_cert_pem", J::Value(aMedias));
                    conns.push_back(copia);
                }
                tr.set("connections", J::Value(conns));
                comprobar(ST::writeTrustStore(dirRot, tr, av), "maestra: se escribe a medias");
                ST::Warning avMedio;
                comprobar(!ST::masterOpensEverything(dirRot, nueva, avMedio),
                          "maestra: una configuracion a medio rotar NO se da por buena");
                igual(avMedio.field, "daemon_tls_server_cert_pem", "maestra: y dice que campo");
            }

            // Una maestra nueva vacia se rechaza ANTES de tocar nada.
            std::string copia2;
            comprobar(!ST::rotateMasterKey(dirRot, nueva, "", copia2, av),
                      "rotar: una clave nueva vacia se rechaza");
            comprobar(av.reason == ST::Reason::NewMasterPasswordEmpty, "rotar: y con su motivo");
            comprobar(copia2.empty(), "rotar: sin dejar copia de nada");

            // Con la clave vieja EQUIVOCADA no se puede descifrar, y hay que decirlo.
            std::string copia3;
            comprobar(!ST::rotateMasterKey(dirRot, "la-que-no-es", "otra", copia3, av),
                      "rotar: con la clave actual equivocada NO se rota");
            comprobar(av.reason == ST::Reason::CannotDecrypt, "rotar: y el motivo es que no descifra");
            igual(av.connection, "Unibody", "rotar: diciendo en qué conexión");
            std::filesystem::remove_all(dirRot);
        }

        // El almacen de confianza usa sus propios motivos, no los de config.
        {
            std::ofstream f(ST::trustStorePath(dir), std::ios::trunc);
            f << "[1,2]";  // valido como JSON, pero no es un objeto
        }
        ST::readTrustStore(dir, a);
        comprobar(a.reason == ST::Reason::TrustNotValid,
                  "el trust-store tiene motivo propio, no el de config");

        std::filesystem::remove_all(dir);
    }
}

void caso42() {
    // --- analizadores de la respuesta al refrescar
    {
        namespace R = zfsmgr::base::refresh;
        igual(R::normalizeMachineUuid("  {ABCD-1234}  "), "abcd-1234",
              "quita las llaves del registro de Windows y baja la caja");
        igual(R::normalizeMachineUuid("{}"), "{}", "unas llaves solas no son un envoltorio");

        igual(R::extractMachineUuid("basura abcd1234-11d3-9d69-0008-c781f39f0000 mas"),
              "abcd1234-11d3-9d69-0008-c781f39f0000", "encuentra el UUID con guiones");
        igual(R::extractMachineUuid("0123456789ABCDEF0123456789abcdef"),
              "0123456789abcdef0123456789abcdef", "y el de 32 digitos seguidos");
        igual(R::extractMachineUuid("primera\nsegunda"), "primera",
              "sin UUID reconocible se queda con la primera linea");
        igual(R::extractMachineUuid("   "), "", "el vacio no inventa");

        {
            const auto kv = R::parseKeyValueOutput(
                "OS_LINE=Linux 6.1\n  version  =  0.92.0  \n=sinclave\nsuelta\nK=a=b\n");
            comprobar(kv.size() == 3, "solo las lineas con clave cuentan");
            comprobar(kv.at("OS_LINE") == "Linux 6.1", "lee el valor");
            comprobar(kv.at("VERSION") == "0.92.0", "la clave sube a mayusculas y se recorta");
            // El valor puede llevar un '=' dentro: solo parte por el PRIMERO.
            comprobar(kv.at("K") == "a=b", "el valor conserva los '=' que lleve dentro");
        }

        {
            const auto ps = R::parsePoolGuidStatusBatch(
                "__ZFSMGR_POOL__: p1\n__ZFSMGR_GUID__: 123\n__ZFSMGR_STATUS_BEGIN__\n"
                "  con sangria\n  otra\n__ZFSMGR_STATUS_END__\n"
                "__ZFSMGR_POOL__:p2\n__ZFSMGR_GUID__:9\n");
            comprobar(ps.size() == 2, "dos pools");
            comprobar(ps.at("p1").guid == "123", "el guid del primero");
            // La sangria INTERIOR se conserva: es parte de lo que ve el usuario en
            // `zpool status`. Solo se recorta el bloque entero por los extremos.
            comprobar(contains(ps.at("p1").status, "  otra"),
                      "la sangria de las lineas de estado se conserva");
            comprobar(ps.at("p2").status.empty(), "un pool sin bloque de estado queda vacio");
            comprobar(R::parsePoolGuidStatusBatch("sin marcadores\n").empty(),
                      "sin marcadores no hay pools");
            comprobar(R::parsePoolGuidStatusBatch("__ZFSMGR_GUID__:9\n").empty(),
                      "un guid sin pool se descarta");
        }

        {
            // La lista se comprueba POR CONTENIDO y no por tamaño: un número solo dice que
            // alguien la tocó, no si lo que metió tenía sentido.
            //
            // Seis son necesarias —sin ellas hay funciones que no se pueden ofrecer— y dos
            // son para ELEGIR: `zstd` y `gzip` deciden el códec de una transfer. Esas
            // dos se sondeaban aparte, con cuatro viajes por SSH cada vez que se abría el
            // diálogo de sincronizar; aquí salen gratis del refresco que ya se hace.
            const auto set = R::zfsmgrUnixCommandSet();
            const std::vector<std::string> esperado = {"zfs",  "zpool", "tar",
                                                       "ssh",  "sh",    "zstd",  "gzip"};
            comprobar(set == esperado, "la lista de herramientas es la que se espera");
            // Y sigue siendo corta a propósito: cada una es una respuesta que el agente tiene
            // que dar en cada refresco.
            comprobar(set.size() <= 10, "la lista de herramientas no ha crecido sin control");
        }
    }
}

void caso43() {
    // --- ejecución de procesos con retroalimentación
    //
    // Estos casos NO son ceremonia: es la pieza que sustituye a QProcess, y sus fallos
    // —tuberías que se llenan, hijos que no mueren, líneas que no salen hasta el final—
    // no se ven leyendo el código. Solo se ven ejecutándolo.
    //
    // POSIX solamente: en Windows haría falta cmd.exe y otras rutas, y una prueba que
    // solo corre en una plataforma es peor que declararlo.
#ifndef _WIN32
    {
        auto comprobar2 = [](bool ok, const char* q) { comprobar(ok, q); };
    // 1) Captura básica y código de salida
        {
            StreamCallbacks cb;
            std::vector<std::string> lineas;
            cb.onStdoutLine = [&](const std::string& l) { lineas.push_back(l); };
            auto r = runExecStream("/bin/sh", {"-c", "echo uno; echo dos; exit 3"}, "", 5000, cb);
            comprobar2(r.rc == 3, "código de salida");
            comprobar2(lineas.size() == 2 && lineas[0] == "uno" && lineas[1] == "dos", "líneas por callback");
            comprobar2(r.out == "uno\ndos\n", "texto completo también");
        }
        // 2) Las líneas llegan MIENTRAS corre, no al final: es el punto de todo esto
        {
            StreamCallbacks cb;
            std::vector<int> momentos;
            const auto t0 = std::chrono::steady_clock::now();
            cb.onStdoutLine = [&](const std::string&) {
                momentos.push_back((int)std::chrono::duration_cast<std::chrono::milliseconds>(
                    std::chrono::steady_clock::now() - t0).count());
            };
            auto r = runExecStream("/bin/sh", {"-c", "echo a; sleep 0.4; echo b"}, "", 5000, cb);
            comprobar2(r.rc == 0, "sale bien");
            comprobar2(momentos.size() == 2, "dos líneas");
            comprobar2(momentos.size() == 2 && momentos[0] < 200 && momentos[1] > 300,
                "la primera llega ANTES de terminar");
        }
        // 3) stderr por separado
        {
            StreamCallbacks cb;
            std::string o, e;
            cb.onStdoutLine = [&](const std::string& l) { o += l; };
            cb.onStderrLine = [&](const std::string& l) { e += l; };
            auto r = runExecStream("/bin/sh", {"-c", "echo salida; echo error >&2"}, "", 5000, cb);
            comprobar2(o == "salida" && e == "error", "stdout y stderr separados");
        }
        // 4) Entrada estándar: hay que CERRARLA o el otro espera para siempre
        {
            StreamCallbacks cb;
            std::string o;
            cb.onStdoutLine = [&](const std::string& l) { o += l; };
            auto r = runExecStream("/bin/cat", {}, "hola mundo\n", 5000, cb);
            comprobar2(r.rc == 0, "cat termina (la entrada se cierra)");
            comprobar2(o == "hola mundo", "cat devuelve lo que se le dio");
        }
        // 5) Entrada GRANDE: la tubería se llena y hay que alternar escritura y lectura
        {
            StreamCallbacks cb;
            const std::string grande(4 * 1024 * 1024, 'x');
            auto r = runExecStream("/bin/cat", {}, grande, 20000, cb);
            comprobar2(r.rc == 0, "4 MB por la entrada no bloquea");
            comprobar2(r.out.size() == grande.size(), "vuelven los 4 MB enteros");
        }
        // 6) Cancelación desde onTick
        {
            StreamCallbacks cb;
            cb.onTick = [](int ms) { return ms < 300; };
            const auto t0 = std::chrono::steady_clock::now();
            auto r = runExecStream("/bin/sh", {"-c", "sleep 30"}, "", 0, cb);
            const int ms = (int)std::chrono::duration_cast<std::chrono::milliseconds>(
                std::chrono::steady_clock::now() - t0).count();
            comprobar2(r.rc == 130, "cancelado da 130");
            comprobar2(ms < 3000, "y corta de verdad, no espera los 30 s");
        }
        // 7) Tiempo límite
        {
            StreamCallbacks cb;
            auto r = runExecStream("/bin/sh", {"-c", "sleep 30"}, "", 400, cb);
            comprobar2(r.rc == 124, "el tiempo límite da 124");
        }
        // 8) timeoutMs=0 es SIN límite, no "cero milisegundos"
        {
            StreamCallbacks cb;
            auto r = runExecStream("/bin/sh", {"-c", "sleep 0.3; echo ya"}, "", 0, cb);
            comprobar2(r.rc == 0 && r.out == "ya\n", "0 = sin límite");
        }
        // 9) Programa inexistente
        {
            StreamCallbacks cb;
            auto r = runExecStream("/no/existe/programa", {}, "", 2000, cb);
            comprobar2(r.rc == 127, "programa inexistente da 127");
        }
        // 10) Retorno de carro como fin de línea (el progreso de zfs send)
        {
            StreamCallbacks cb;
            std::vector<std::string> l;
            cb.onStdoutLine = [&](const std::string& x) { l.push_back(x); };
            auto r = runExecStream("/bin/sh", {"-c", "printf 'a\\rb\\rc'"}, "", 5000, cb);
            comprobar2(l.size() == 3, "el retorno de carro corta línea (progreso de zfs send)");
        }
        // 11) Argumentos con caracteres que un shell interpretaría
        {
            StreamCallbacks cb;
            std::string o;
            cb.onStdoutLine = [&](const std::string& x) { o += x; };
            auto r = runExecStream("/bin/echo", {"a;rm -rf /", "b|c", "d$e"}, "", 5000, cb);
            comprobar2(o == "a;rm -rf / b|c d$e", "sin shell: los metacaracteres son literales");
        }
        // 12) Salida sin salto final
        {
            StreamCallbacks cb;
            std::vector<std::string> l;
            cb.onStdoutLine = [&](const std::string& x) { l.push_back(x); };
            auto r = runExecStream("/bin/printf", {"sin salto"}, "", 5000, cb);
            comprobar2(l.size() == 1 && l[0] == "sin salto", "la última línea sin salto se entrega");
        }
    }
#endif
}

void caso44() {
    // --- zfsm://  nombrar cualquier elemento del arbol
    {
        namespace U = zfsmgr::base;
        U::ZfsmUrl u;
        std::string err;

        // Lo que nombra lo decide cuantos tramos hay, no la seccion.
        comprobar(U::parseZfsmUrl("zfsm://unibody", u, err) && u.kind == U::ZfsmKind::Connection,
                  "solo conexion");
        igual(u.connection, "unibody", "la conexion es la autoridad");
        // Un pool ES un dataset en ZFS: `zfs list sback` lo devuelve. Por eso no hay
        // clase aparte, y por eso puede tener snapshots.
        comprobar(U::parseZfsmUrl("zfsm://unibody/sback", u, err) && u.kind == U::ZfsmKind::Dataset,
                  "un tramo tambien es un dataset");
        comprobar(u.isPoolRoot(), "y ademas es la raiz de su pool");
        igual(u.pool, "sback", "el primer tramo es el pool");
        comprobar(U::parseZfsmUrl("zfsm://unibody/sback/user", u, err)
                      && u.kind == U::ZfsmKind::Dataset && !u.isPoolRoot(),
                  "dos tramos son un dataset que NO es la raiz");
        // El nombre ZFS sale ya montado, que es como se le pasa a `zfs`.
        igual(u.dataset, "sback/user", "el dataset lleva el pool delante");
        igual(u.zfsName(), "sback/user", "nombreZfs sin snapshot");

        comprobar(U::parseZfsmUrl("zfsm://unibody/sback/user@ayer", u, err)
                      && u.kind == U::ZfsmKind::Snapshot,
                  "con @ es un snapshot");
        igual(u.snapshot, "ayer", "el snapshot va sin @");
        igual(u.dataset, "sback/user", "y el dataset no se lo lleva");
        igual(u.zfsName(), "sback/user@ayer", "nombreZfs como lo escribe ZFS");

        // El fragmento es el arbol: seccion y despues la ruta dentro.
        comprobar(U::parseZfsmUrl("zfsm://unibody/sback/user+properties/compression", u, err),
                  "una propiedad");
        igual(u.section, "properties", "la seccion, en ingles");
        comprobar(u.detail.size() == 1 && u.detail[0] == "compression", "el detalle");
        comprobar(U::parseZfsmUrl("zfsm://unibody/sback/user+content/docs/a.pdf", u, err)
                      && u.detail.size() == 2 && u.detail[1] == "a.pdf",
                  "un fichero dentro del contenido");
        comprobar(U::parseZfsmUrl("zfsm://unibody+daemon", u, err)
                      && u.kind == U::ZfsmKind::Connection && u.section == "daemon",
                  "una seccion de la conexion");
        // Una seccion desconocida NO se rechaza: el arbol puede ganar pestañas.
        comprobar(U::parseZfsmUrl("zfsm://unibody/sback/user+loquesea", u, err),
                  "una seccion desconocida se acepta");
        // La seccion no distingue mayusculas.
        comprobar(U::parseZfsmUrl("zfsm://u/p/d+PROPERTIES", u, err) && u.section == "properties",
                  "la seccion se normaliza a minusculas");
        // Bookmarks, with ZFS's own syntax.
        comprobar(U::parseZfsmUrl("zfsm://u/p/d#mark", u, err) && u.kind == U::ZfsmKind::Bookmark
                      && u.dataset == "p/d" && u.bookmark == "mark" && u.snapshot.empty()
                      && u.zfsName() == "p/d#mark",
                  "zfsm: a bookmark");
        comprobar(U::formatZfsmUrl(u) == "zfsm://u/p/d#mark",
                  "zfsm: a bookmark comes back the same");
        comprobar(U::parseZfsmUrl("zfsm://u/p/d#mark+properties/guid", u, err)
                      && u.bookmark == "mark" && u.section == "properties" && u.detail.size() == 1,
                  "zfsm: a bookmark has its properties");
        comprobar(!U::parseZfsmUrl("zfsm://u/p/d#mark+content", u, err),
                  "zfsm: and nothing else: no files in a bookmark");
        comprobar(!U::parseZfsmUrl("zfsm://u/p/d@s#mark", u, err)
                      && !U::parseZfsmUrl("zfsm://u/p/d#mark@s", u, err),
                  "zfsm: a snapshot or a bookmark, not both");
        comprobar(!U::parseZfsmUrl("zfsm://u#mark", u, err)
                      && !U::parseZfsmUrl("zfsm://u/p/d#", u, err)
                      && !U::parseZfsmUrl("zfsm://u/p/d#a#b", u, err),
                  "zfsm: a bookmark needs a dataset and one name");
        {
            U::ZfsmUrl conEspacio;
            comprobar(U::parseZfsmUrl("zfsm://u/p/d#a%20b", conEspacio, err)
                          && conEspacio.bookmark == "a b"
                          && U::formatZfsmUrl(conEspacio) == "zfsm://u/p/d#a%20b",
                      "zfsm: a bookmark name is percent-encoded");
        }
        {
            namespace SN = zfsmgr::commands::snapshots;
            comprobar(SN::bookmarkProblem("p/d@s", "p/d#m").empty()
                          && SN::bookmarkProblem("p/d#a", "p/d#b").empty()
                          && SN::bookmarkProblem("p/d@s", "p/d#con espacio").empty(),
                      "bookmark: from a snapshot or a bookmark, to a bookmark");
            igual(SN::bookmarkProblem("p/d@s", "p/otro#m"), std::string("dataset"),
                  "bookmark: on the dataset of what it marks");
            igual(SN::bookmarkProblem("p/d", "p/d#m"), std::string("source"),
                  "bookmark: the source is a snapshot or a bookmark");
            igual(SN::bookmarkProblem("p/d@s", "p/d@t"), std::string("target"),
                  "bookmark: the target is a bookmark");
            igual(SN::bookmarkProblem("p/d@s", "p/d#m;rm"), std::string("target"),
                  "bookmark: only what ZFS allows in a name");
            igual(SN::bookmarkProblem("p/d@s@t", "p/d#m"), std::string("source"),
                  "bookmark: one mark in the source");
            comprobar(SN::argvBookmark("p/d@s", "p/d#m")
                              == std::vector<std::string>{"--mutate-zfs-bookmark", "p/d@s", "p/d#m"}
                          && SN::argvBookmark("p/d@s", "q/d#m").empty(),
                      "bookmark: the daemon verb, or nothing when it is wrong");
        }
        comprobar(std::string(zfsmgr::base::zfsprops::incrementalFlagFor("p/d@s")) == "-I"
                      && std::string(zfsmgr::base::zfsprops::incrementalFlagFor("p/d#m")) == "-i"
                      && std::string(zfsmgr::base::zfsprops::incrementalFlagFor("#m")) == "-i",
                  "send: -I from a snapshot, -i from a bookmark");
        // A «+» after the section is part of the file name, and survives a round trip.
        comprobar(U::parseZfsmUrl("zfsm://u/p/d+content/src/c++/a#1.txt", u, err)
                      && u.section == "content" && u.detail.size() == 3 && u.detail[1] == "c++"
                      && u.detail[2] == "a#1.txt",
                  "zfsm: '+' and '#' inside a file name are the file's");
        {
            U::ZfsmUrl again;
            comprobar(U::parseZfsmUrl(U::formatZfsmUrl(u), again, err) && again.detail == u.detail,
                      "zfsm: and they come back the same after formatting");
        }
        comprobar(U::parseZfsmUrl("ZFSM://u/p/d", u, err), "el esquema tampoco distingue caja");

        // Espacios: ZFS los admite en los nombres, asi que hay que codificarlos.
        comprobar(U::parseZfsmUrl("zfsm://unibody/sback/con%20espacio", u, err)
                      && u.dataset == "sback/con espacio",
                  "un nombre con espacio, codificado");
        igual(U::percentEncodeSegment("con espacio"), "con%20espacio", "y al reves");
        // Los tres separadores de esta sintaxis, dentro de un nombre.
        igual(U::percentEncodeSegment("a/b@c#d"), "a%2Fb%40c%23d", "los separadores se codifican");
        // Los legales de ZFS que NO hay que codificar: seria ruido inutil.
        igual(U::percentEncodeSegment("a-b_c.d:e"), "a-b_c.d:e", "los legales de ZFS van tal cual");

        // El caso que el modelo anterior rechazaba por error: un pool ES un dataset, así
        // que puede tener snapshots. Variable propia para no pisar la de arriba.
        {
            U::ZfsmUrl pu;
            std::string pe;
            comprobar(U::parseZfsmUrl("zfsm://OldLau/winpool@snap1", pu, pe), "snapshot de un POOL");
            comprobar(pu.kind == U::ZfsmKind::Snapshot, "y es de clase snapshot");
            comprobar(pu.isPoolRoot(), "sobre la raiz del pool");
            igual(pu.zfsName(), "winpool@snap1", "nombreZfs del snapshot de un pool");
        }

        // Ida y vuelta: es lo que impide que las dos mitades se separen con el tiempo.
        for (const char* caso : {"zfsm://unibody", "zfsm://unibody+daemon", "zfsm://unibody/sback",
                                 "zfsm://unibody/sback/user", "zfsm://unibody/sback/user@ayer",
                                 "zfsm://unibody/sback/user+properties/compression",
                                 "zfsm://unibody/sback/user+content/docs/a.pdf",
                                 "zfsm://local/winpool/sa@antes%20de%20migrar"}) {
            U::ZfsmUrl x;
            std::string e2;
            comprobar(U::parseZfsmUrl(caso, x, e2), std::string("analiza: ") + caso);
            igual(U::formatZfsmUrl(x), caso, std::string("ida y vuelta: ") + caso);
        }

        // Lo que debe RECHAZAR, y por que.
        struct {
            const char* url;
            const char* porque;
        } malas[] = {
            {"http://unibody/sback", "otro esquema"},
            {"zfsm://", "sin conexion"},
            {"zfsm:///sback", "conexion vacia"},
            {"zfsm://u/p/d@", "'@' sin nombre"},
            {"zfsm://u/p/d@a@b", "dos '@'"},
            {"zfsm://u/p/d@con/barra", "el snapshot no lleva '/'"},
            {"zfsm://u/p//d", "tramo vacio"},
            {"zfsm://u/p/d+", "'+' sin seccion"},
            {"zfsm://u/p/d%ZZ", "por-ciento invalido"},
            {"zfsm://u/p/d%4", "por-ciento a medias"},
        };
        for (const auto& m : malas) {
            U::ZfsmUrl x;
            std::string e2;
            comprobar(!U::parseZfsmUrl(m.url, x, e2),
                      std::string("rechaza (") + m.porque + "): " + m.url);
            comprobar(!e2.empty(), std::string("y explica por que: ") + m.url);
        }
    }
}

void caso45() {
    // --- transportcmd: la parte del transporte que decide y analiza texto.
    //
    // Estos valores esperados NO estan inventados: salen de contrastar la traduccion
    // contra la version con Qt sobre 9.279 casos, con control negativo para comprobar
    // que el contraste sabe fallar. Se fijan aqui para que no se pierdan cuando el
    // arnes de contraste se tire.
    {
        namespace T = zfsmgr::base::transport;

        // Que clase de maquina hay al otro lado.
        zfsmgr::base::ConnectionProfile win;
        win.osType = "Windows 11";
        win.connType = "SSH";
        zfsmgr::base::ConnectionProfile lin;
        lin.osType = "Linux";
        lin.connType = "local";  // en minuscula: la comparacion no distingue mayusculas
        comprobar(T::isWindowsConnection(win), "isWindowsConnection: Windows 11");
        comprobar(!T::isWindowsConnection(lin), "isWindowsConnection: Linux no");
        comprobar(T::isLocalConnection(lin), "isLocalConnection: 'local' en minuscula");
        comprobar(!T::isLocalConnection(win), "isLocalConnection: SSH no");

        // La clave sale de las COORDENADAS, no de la posicion en la lista.
        zfsmgr::base::ConnectionProfile k;
        k.username = "  Eladio  ";
        k.host = " OldLau.LOCAL ";
        k.port = 0;
        k.keyPath = " /k/id_rsa ";
        igual(T::remoteDaemonTlsCacheKey(k), "eladio|oldlau.local|22|/k/id_rsa",
              "remoteDaemonTlsCacheKey: recorta, baja a minusculas y pone el 22 por omision");

        // Que ordenes cambian el estado del otro lado. Es la funcion de la que depende
        // que una mutacion que pudo llegar NO se reenvie.
        struct { const char* verbo; bool muta; } verbos[] = {
            {"--mutate-zfs-destroy", true}, {"--zfs-pipe-local", true},
            {"--zfs-send-to-peer", true},   {"--zfs-recv-listen", true},
            {"--repair-alt-mountpoints", true},
            {"--job-submit", true},         {"--job-cancel", true},
            {"--dump-zfs-list-all", false}, {"--health", false},
            {"--heartbeat", false},         {"--job-status", false},
        };
        for (const auto& v : verbos) {
            comprobar(T::isMutatingAgentCommand({v.verbo}) == v.muta,
                      std::string("isMutatingAgentCommand: ") + v.verbo);
        }
        comprobar(!T::isMutatingAgentCommand({}), "isMutatingAgentCommand: vacio no muta");

        // El corte por separador respeta las comillas. Un directorio llamado
        // «Copias & Backups» truncaba la orden, y con --mutate-advanced-todir ese
        // directorio lo elige el usuario: se perdian el destino y el indicador de borrar.
        {
            std::vector<std::string> a;
            const std::string cmd = daemonpayload::unixBinPath()
                                    + " --mutate-advanced-todir '/tmp/Copias & Backups' 1";
            comprobar(T::extractLocalAgentArgs(cmd, a), "extractLocalAgentArgs: reconoce la ruta Unix");
            comprobar(a.size() == 3, "extractLocalAgentArgs: tres argumentos",
                      "obtenidos " + std::to_string(a.size()));
            if (a.size() == 3) {
                igual(a[1], "/tmp/Copias & Backups",
                      "extractLocalAgentArgs: el '&' entrecomillado NO corta");
                igual(a[2], "1", "extractLocalAgentArgs: no se pierde el ultimo argumento");
            }
        }
        {
            // Y sin comillas si corta, que es lo que evita ejecutar lo que venga detras.
            std::vector<std::string> a;
            comprobar(T::extractLocalAgentArgs(daemonpayload::unixBinPath() + " --dump-x & echo y", a),
                      "extractLocalAgentArgs: corta en el '&' suelto");
            comprobar(a.size() == 1 && a[0] == "--dump-x",
                      "extractLocalAgentArgs: se queda con el verbo y tira el resto",
                      "argumentos: " + std::to_string(a.size()));
        }
        {
            // La ruta de WINDOWS tambien. Buscar solo la Unix es lo que dejaba a Windows
            // fuera del RPC: el comando se iba por SSH en crudo, sin el mTLS del tunel.
            std::vector<std::string> a;
            comprobar(T::extractLocalAgentArgs("& \"" + daemonpayload::windowsBinPath() + "\" --health", a),
                      "extractLocalAgentArgs: reconoce la ruta Windows");
            comprobar(a.size() == 1 && a[0] == "--health", "extractLocalAgentArgs: --health");
        }
        {
            // Los verbos que el daemon NO sirve por RPC se quedan fuera a proposito.
            std::vector<std::string> a;
            comprobar(!T::extractLocalAgentArgs(
                          daemonpayload::unixBinPath() + " --mutate-shell-generic 'zfs list'", a),
                      "extractLocalAgentArgs: --mutate-shell-generic no se desvia al RPC");
            comprobar(!T::extractLocalAgentArgs("zfs list -H -p", a),
                      "extractLocalAgentArgs: sin marcador, no es del agente");
        }

        // El volcado TLS que llega por SSH.
        {
            T::RemoteTlsBundle b;
            const std::string txt =
                "__ZFSMGR_AGENT_PORT__:47700\n"
                "__ZFSMGR_TLS_BEGIN__:/etc/zfsmgr/tls/server.crt\n  AAA  \n"
                "__ZFSMGR_TLS_END__:/etc/zfsmgr/tls/server.crt\n"
                "__ZFSMGR_TLS_BEGIN__:/etc/zfsmgr/tls/client.crt\nBBB\n"
                "__ZFSMGR_TLS_END__:/etc/zfsmgr/tls/client.crt\n";
            comprobar(T::parseRemoteDaemonTlsBundle(txt, b), "parseRemoteDaemonTlsBundle: server+client bastan");
            igual(b.serverCertPem, "AAA\n", "bundle: el contenido se recorta y acaba en salto");
            igual(b.clientCertPem, "BBB\n", "bundle: certificado de cliente");
            comprobar(b.port == 47700, "bundle: el puerto anunciado");
            comprobar(!b.clientKeyIncluded, "bundle: sin clave privada, y se dice");
            // Sin certificado de cliente no hay conversacion posible.
            T::RemoteTlsBundle b2;
            comprobar(!T::parseRemoteDaemonTlsBundle(
                          "__ZFSMGR_TLS_BEGIN__:/x/server.crt\nA\n__ZFSMGR_TLS_END__:/x/server.crt\n", b2),
                      "parseRemoteDaemonTlsBundle: falta el del cliente");
            // Un END que no casa con su BEGIN no guarda nada.
            T::RemoteTlsBundle b3;
            comprobar(!T::parseRemoteDaemonTlsBundle(
                          "__ZFSMGR_TLS_BEGIN__:/x/server.crt\nA\n__ZFSMGR_TLS_END__:/otro\n", b3),
                      "parseRemoteDaemonTlsBundle: el END tiene que casar");
        }

        // agent.conf: lo que no aparezca conserva su valor por omision.
        {
            const auto c = T::parseLocalAgentConfig("# nota\n\nPORT = 47700 \nBIND=  \"::1\"  \n"
                                                    "TLS_CERT='/a/b.crt'\nsinigual\n=novale\n");
            igual(c.bindAddress, "::1", "agent.conf: se quitan las comillas y los espacios");
            comprobar(c.port == 47700, "agent.conf: PORT vale igual que AGENT_PORT");
            igual(c.tlsCertPath, "/a/b.crt", "agent.conf: TLS_CERT");
            igual(c.tlsClientKeyPath, T::defaultAgentTlsClientKeyPath(),
                  "agent.conf: lo ausente conserva su valor por omision");
            // Un puerto fuera de rango o con basura detras NO se acepta: medio leido es
            // peor que ninguno.
            comprobar(T::parseLocalAgentConfig("PORT=70000\n").port == 47653, "agent.conf: 70000 no vale");
            comprobar(T::parseLocalAgentConfig("PORT=12x\n").port == 47653, "agent.conf: '12x' no vale");
        }

        // El ruido con forma de XML que escupe PowerShell por la salida de error.
        igual(T::sanitizeWindowsCliXml("#< CLIXML\n<Objs Version=\"1.1\"><S>x</S></Objs>"), "",
              "sanitizeWindowsCliXml: solo preambulo");
        igual(T::sanitizeWindowsCliXml("salida util\n#< CLIXML<objs version=\"1\">basura"), "salida util",
              "sanitizeWindowsCliXml: sin distinguir mayusculas, y conserva lo util");
        igual(T::sanitizeWindowsCliXml("hola"), "hola", "sanitizeWindowsCliXml: sin CLIXML no toca nada");

        // Reintentar sin multiplexado SOLO ante lo que delata que el socket de control no
        // sirve; ante cualquier otro fallo seria esconder el problema.
        comprobar(T::shouldRetrySshWithoutMultiplexing("mux_client: getsockname failed"),
                  "shouldRetrySsh: getsockname failed");
        comprobar(T::shouldRetrySshWithoutMultiplexing("NOT A SOCKET"), "shouldRetrySsh: en mayusculas");
        comprobar(!T::shouldRetrySshWithoutMultiplexing("Permission denied (publickey)."),
                  "shouldRetrySsh: una clave rechazada NO se reintenta");

        // wrapRemoteCommand. En una conexion que no es Windows no toca NADA.
        igual(T::wrapRemoteCommand(lin, "zfs list -H -p"), "zfs list -H -p",
              "wrapRemoteCommand: fuera de Windows pasa tal cual");
        {
            // En Windows va en base64 de UTF-16LE, que es lo que come -EncodedCommand.
            const std::string w = T::wrapRemoteCommand(win, "zfs list");
            comprobar(zfsmgr::base::startsWith(w, "powershell -NoProfile -NonInteractive -EncodedCommand "),
                      "wrapRemoteCommand: -EncodedCommand", w.substr(0, 60));
            std::string crudo;
            comprobar(zfsmgr::base::base64Decode(w.substr(w.rfind(' ') + 1), crudo),
                      "wrapRemoteCommand: el base64 se descodifica");
            // UTF-16LE: cada caracter ASCII deja un byte nulo detras.
            comprobar(crudo.size() % 2 == 0 && crudo.size() > 2 && crudo[1] == '\0',
                      "wrapRemoteCommand: es UTF-16LE, no UTF-8");
            comprobar(zfsmgr::base::endsWith(crudo, std::string("z\0f\0s\0 \0l\0i\0s\0t\0", 16)),
                      "wrapRemoteCommand: la orden va al final del prologo");
        }
        {
            // El prologo Unix «PATH="..."; export PATH; » se quita: en PowerShell es un
            // error de sintaxis, y el prologo de PowerShell ya pone las rutas de OpenZFS.
            const std::string con = T::wrapRemoteCommand(win, "PATH=\"/usr/sbin\"; export PATH; zfs list");
            igual(con, T::wrapRemoteCommand(win, "zfs list"),
                  "wrapRemoteCommand: se retira el prologo PATH de sintaxis Unix");
            // Pero solo entero: sin el ';' final no es ese prologo y no se toca.
            comprobar(T::wrapRemoteCommand(win, "PATH=\"a\"; export PATH") != T::wrapRemoteCommand(win, ""),
                      "wrapRemoteCommand: un prologo a medias no se retira");
        }
    }
}

void caso46() {
    // --- Las piezas que sostienen un tunel: un proceso que sigue VIVO entre llamadas, un
    // puerto libre y la sonda de «ya acepta conexiones». Aqui se prueban contra un
    // proceso local; contra un `ssh -L` de verdad se probaron aparte, y el tunel tardo
    // 832 ms en aceptar conexiones, que son los ~830 ms que ya documentaba el codigo.
    {
        namespace P = zfsmgr::base;

        const std::uint16_t p1 = P::reserveFreeLocalPort();
        const std::uint16_t p2 = P::reserveFreeLocalPort();
        comprobar(p1 != 0 && p2 != 0, "reserveFreeLocalPort: devuelve puertos");
        comprobar(p1 != p2, "reserveFreeLocalPort: dos llamadas no dan el mismo");
        comprobar(!P::canConnectLocal(p1, 200),
                  "canConnectLocal: en un puerto reservado y soltado no escucha nadie");
        comprobar(!P::canConnectLocal(0, 200), "canConnectLocal: el puerto 0 no vale");

        {
            P::ChildProcess c;
            comprobar(c.start("sleep", {"30"}), "ChildProcess: arranca");
            comprobar(c.pid() > 0, "ChildProcess: tiene pid");
            comprobar(c.isRunning(), "ChildProcess: sigue vivo");
            c.stop(1500);
            comprobar(!c.isRunning(), "ChildProcess: stop() lo termina");
            c.stop(1500);  // idempotente: llamarlo dos veces no debe romper nada
            comprobar(!c.isRunning(), "ChildProcess: stop() es idempotente");
        }
        {
            // Un programa que no existe: el hijo muere con 127 y NO se queda de zombi.
            P::ChildProcess c;
            c.start("no-existe-xyz-123", {});
            std::this_thread::sleep_for(std::chrono::milliseconds(150));
            comprobar(!c.isRunning(), "ChildProcess: un programa inexistente no queda vivo");
        }
        {
            // El destructor MATA. Un `ssh -L` que sobrevive a quien lo creo deja un puerto
            // escuchando y una conexion abierta contra la otra maquina, y nadie los cierra.
            long long pid = 0;
            {
                P::ChildProcess c;
                c.start("sleep", {"30"});
                pid = c.pid();
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
#ifdef _WIN32
            // `kill(pid, 0)` es POSIX. En Windows el destructor mata al hijo por otro
            // camino —TerminateProcess—, y comprobarlo pide la API de procesos de allí;
            // lo que se puede afirmar aquí sin ella es que hubo hijo.
            comprobar(pid > 0, "ChildProcess: hubo hijo");
#else
            comprobar(pid > 0 && ::kill(static_cast<pid_t>(pid), 0) != 0,
                      "ChildProcess: el destructor mata al hijo");
#endif
        }
    }
}

void caso47() {
    // --- El transporte de alto nivel. Lo que necesita una maquina se probo aparte, contra
    // un daemon real por SSH; aqui queda lo que se puede afirmar sin salir de esta.
    {
        namespace T = zfsmgr::base::transport;

        // La direccion de ESCUCHA no sirve como direccion de CONEXION: 0.0.0.0 y :: quieren
        // decir «en todas», y a eso no se conecta nadie.
        igual(T::bindAddressToConnectHost("0.0.0.0"), "127.0.0.1", "bind: 0.0.0.0 no es un destino");
        igual(T::bindAddressToConnectHost("::"), "127.0.0.1", "bind: :: tampoco");
        igual(T::bindAddressToConnectHost("192.168.1.5"), "192.168.1.5", "bind: una IPv4 concreta se respeta");
        igual(T::bindAddressToConnectHost("::1"), "::1", "bind: una IPv6 concreta se respeta");
        igual(T::bindAddressToConnectHost("localhost"), "127.0.0.1",
              "bind: lo que no es una IP se toma como el daemon local");
        igual(T::bindAddressToConnectHost(""), "127.0.0.1", "bind: vacio");

        // Resolucion de nombres: solo se usa para CONTARLO en el registro.
        const auto r = T::resolveHostAddresses("localhost");
        comprobar(r.ok && !r.addresses.empty(), "resolveHostAddresses: localhost resuelve");
        comprobar(!T::resolveHostAddresses("no.existe.invalido.zfsmgr").ok,
                  "resolveHostAddresses: un nombre inexistente falla y lo dice");
        comprobar(!T::resolveHostAddresses("").ok, "resolveHostAddresses: vacio no resuelve");

        // La sesion sin nada puesto no debe reventar: un CLI de solo lectura vive asi.
        {
            TransportSession vacia;
            vacia.log(TransportSession::Level::Info, "nadie escucha");  // no revienta
            std::string u;
            std::string c;
            comprobar(!vacia.askCredentials("x", u, c),
                      "sesion sin proveedor de credenciales: devuelve false");
            comprobar(vacia.breathe(true) && vacia.breathe(false),
                      "sesion sin pump: respira() dice que siga en los dos contextos");
            comprobar(vacia.tunnelsAllowedFromHere(),
                      "sesion sin restriccion de hilo: se pueden montar tuneles");
            std::string e;
            comprobar(!vacia.persistTls(ConnectionProfile{}, "a", "b", "c", 1, &e)
                          && !e.empty(),
                      "sesion sin donde guardar el TLS: falla y explica");
        }

        // El destino del registro distingue el mensaje general del de una conexion.
        {
            TransportSession ses;
            std::vector<std::string> visto;
            ses.sink = [&visto](TransportSession::Level n, const std::string& id,
                                const std::string& m) {
                visto.push_back(std::to_string(static_cast<int>(n)) + "|" + id + "|" + m);
            };
            ses.log(TransportSession::Level::Warn, "general");
            ses.logConn(TransportSession::Level::Error, "unib", "de conexion");
            comprobar(visto.size() == 2, "sink: llegan los dos");
            if (visto.size() == 2) {
                igual(visto[0], "2||general", "sink: el general va sin identificador");
                igual(visto[1], "3|unib|de conexion", "sink: el de conexion lo lleva");
            }
        }

        // El desvio al hilo donde se pueden montar tuneles.
        {
            TransportSession ses;
            bool ejecutado = false;
            ses.onTheTunnelThread([&] { ejecutado = true; });
            comprobar(ejecutado, "enElHiloDeTuneles: sin restriccion, se ejecuta en linea");

            ejecutado = false;
            bool desviado = false;
            ses.tunnelsAllowedHere = [] { return false; };
            ses.runWhereTunnelsAllowed = [&desviado](const std::function<void()>& t) {
                desviado = true;
                t();
            };
            ses.onTheTunnelThread([&] { ejecutado = true; });
            comprobar(desviado && ejecutado, "enElHiloDeTuneles: con restriccion, se desvia");

            // Y si NO hay a donde desviar, se ejecuta igualmente: no hacerlo dejaria la
            // operacion sin ocurrir, que es peor.
            ses.runWhereTunnelsAllowed = nullptr;
            ejecutado = false;
            ses.onTheTunnelThread([&] { ejecutado = true; });
            comprobar(ejecutado, "enElHiloDeTuneles: sin desvio posible, se hace aqui");
        }

        // Con el transporte de mentira puesto NO se abre ninguna conexion. Lo que no sea
        // una invocacion del agente se anota y fracasa: es lo que permite afirmar en un
        // test que algo NO debia irse por shell.
        {
            TransportSession ses;
            ses.transportForTest = [](const std::vector<std::string>& argv, std::string& out,
                                      std::string& err, int& rc) {
                out = "argv:" + std::to_string(argv.size());
                err.clear();
                rc = 0;
                return true;
            };
            ConnectionProfile p;
            p.id = "x";
            p.connType = "SSH";
            p.host = "no.se.debe.contactar";
            std::string out;
            std::string err;
            int rc = -1;
            comprobar(T::runSsh(ses, p, daemonpayload::unixBinPath() + " --dump-x uno", 1000, out,
                                err, rc),
                      "transporte de prueba: la orden del agente se atiende");
            igual(out, "argv:2", "transporte de prueba: llegan los argumentos, no la cadena");
            comprobar(ses.callsForTest.size() == 1 && !ses.callsForTest[0].argv.empty(),
                      "transporte de prueba: se anota con argv");

            comprobar(!T::runSsh(ses, p, "zfs list -H", 1000, out, err, rc),
                      "transporte de prueba: una orden de shell FRACASA");
            comprobar(rc == 127, "transporte de prueba: y con rc=127");
            comprobar(ses.callsForTest.size() == 2 && ses.callsForTest[1].argv.empty()
                          && !ses.callsForTest[1].shellCommand.empty(),
                      "transporte de prueba: se anota como cadena de shell");
        }
    }
}

void caso48() {
    // --- Las banderas de `zfs send` que se dejan llegar al mandato.
    //
    // Esta lista es una frontera de SEGURIDAD, no una comodidad: lo que la pase acaba en el
    // argv de un `zfs send` que corre con privilegios. Por eso se comprueba también el caso
    // que la motivó —un nombre de dataset colado entre las banderas—, y no solo que las
    // buenas pasen: un validador que acepte todo también haría pasar las buenas.
    {
        using zfsmgr::base::zfsprops::areValidSendFlags;
        std::string mala;
        comprobar(areValidSendFlags("", mala), "send: sin banderas vale");
        comprobar(areValidSendFlags("-w -L -c", mala), "send: las banderas de verdad pasan");
        comprobar(areValidSendFlags("-R -X tank/otro", mala),
                  "send: -X se lleva su dataset por delante");
        comprobar(!areValidSendFlags("tank/otro@ayer", mala),
                  "send: un dataset suelto NO pasa");
        igual(mala, "tank/otro@ayer", "send: y se dice cuál era");
        comprobar(!areValidSendFlags("-w tank/otro@ayer", mala),
                  "send: ni escondido detrás de una buena");
        comprobar(!areValidSendFlags("-Z", mala), "send: una bandera inventada NO pasa");
        comprobar(!areValidSendFlags("-i tank@a", mala),
                  "send: -i es del programa, no del usuario");
        comprobar(!areValidSendFlags("-t testigo", mala),
                  "send: -t tampoco");
        comprobar(!areValidSendFlags("-R -X", mala), "send: -X sin dataset NO pasa");
        // Agrupadas: es como las escribe OpenZFS y como las manda el planificador.
        comprobar(areValidSendFlags("-wLec", mala), "send: un grupo de banderas buenas pasa");
        comprobar(!areValidSendFlags("-wLZ", mala), "send: un grupo con una ajena NO pasa");
        igual(mala, "-wLZ", "send: y se señala el grupo entero, no una letra suelta");
        comprobar(!areValidSendFlags("-wX", mala),
                  "send: un grupo con una que lleva valor tampoco: no se sabe dónde empieza");
        // A dry run writes no stream: it must be told apart from a transfer.
        using zfsmgr::base::zfsprops::asksDryRun;
        comprobar(asksDryRun("-w -n") && asksDryRun("-nv") && asksDryRun("-wLn"),
                  "send: -n, alone or grouped, is a dry run");
        comprobar(!asksDryRun("") && !asksDryRun("-w -L") && !asksDryRun("-v -P"),
                  "send: without -n it is not");
        comprobar(!asksDryRun("-R -X tank/nombre") && asksDryRun("-R -X tank/nombre -n"),
                  "send: an «n» inside the value of -X does not count");
    }
}

void caso49() {
    // --- Las instantáneas programadas (GSA).
    //
    // Estas reglas vivían dentro de la interfaz gráfica y en ningún sitio más. Al traerlas
    // aquí lo que se gana no es compartirlas: es que por fin se puedan comprobar, porque
    // antes hacía falta arrancar Qt y una ventana para llegar a ellas.
    {
        namespace G = zfsmgr::base::gsa;
        const auto siempreExiste = [](const std::string&) { return true; };
        const auto nuncaExiste = [](const std::string&) { return false; };
        G::Reason m;

        // Leer las propiedades.
        G::Schedule p;
        comprobar(G::fromProperties({{"org.zfsmgr:schedule-enabled", "on"},
                                       {"org.zfsmgr:schedule-daily", "7"},
                                       {"org.zfsmgr:schedule-hourly", ""}},
                                      p, m),
                  "gsa: se leen las propiedades");
        comprobar(p.enabled && p.daily == 7 && p.hourly == 0,
                  "gsa: vacío es 0 y «on» es activado");
        comprobar(G::fromProperties({{"ORG.ZFSMGR:SCHEDULE-ENABLED", "yes"}}, p, m) && p.enabled,
                  "gsa: el nombre de la propiedad no distingue mayúsculas");
        comprobar(G::fromProperties({{"org.zfsmgr:schedule-enabled", "quizá"}}, p, m) && !p.enabled,
                  "gsa: un booleano que no se entiende es «off», que es lo conservador");
        comprobar(!G::fromProperties({{"org.zfsmgr:schedule-daily", "7d"}}, p, m),
                  "gsa: «7d» NO es una retención");
        comprobar(m.failure == G::Failure::RetentionNotAnInteger && m.detail == "org.zfsmgr:schedule-daily",
                  "gsa: y se dice cuál de las cinco");
        comprobar(!G::fromProperties({{"org.zfsmgr:schedule-yearly", "-1"}}, p, m),
                  "gsa: una retención negativa tampoco");

        // Ida y vuelta: lo escrito se vuelve a leer igual.
        G::Schedule q;
        q.enabled = true; q.recursive = true; q.daily = 7; q.target = "zfsm://oldlau/tank/copias";
        G::Schedule vuelta;
        comprobar(G::fromProperties(G::toProperties(q), vuelta, m),
                  "gsa: lo escrito se vuelve a leer");
        comprobar(vuelta.enabled && vuelta.recursive && vuelta.daily == 7
                      && vuelta.target == "zfsm://oldlau/tank/copias",
                  "gsa: y llega igual");

        // Las reglas, una a una, con su control.
        G::Schedule base;
        base.enabled = true; base.daily = 7;
        comprobar(G::isValid("tank/datos", base, siempreExiste, m), "gsa: la mínima válida vale");

        G::Schedule sinRet = base; sinRet.daily = 0;
        comprobar(!G::isValid("tank/datos", sinRet, siempreExiste, m),
                  "gsa: activada y sin retenciones NO vale");
        comprobar(m.failure == G::Failure::EnabledWithNoRetention && m.dataset == "tank/datos",
                  "gsa: con su motivo y su dataset");

        G::Schedule apagadaSinRet = sinRet; apagadaSinRet.enabled = false;
        comprobar(G::isValid("tank/datos", apagadaSinRet, siempreExiste, m),
                  "gsa: apagada y sin retenciones SÍ vale: no hace nada");

        G::Schedule nivelar = base; nivelar.level = true;
        comprobar(!G::isValid("tank/datos", nivelar, siempreExiste, m),
                  "gsa: nivelar sin destino NO vale");
        comprobar(m.failure == G::Failure::LevelWithNoTarget, "gsa: y lo dice");

        nivelar.target = "tank/copias";
        comprobar(!G::isValid("tank/datos", nivelar, siempreExiste, m),
                  "gsa: un destino que no es URL NO vale");
        comprobar(m.failure == G::Failure::MalformedTarget, "gsa: y lo dice");

        nivelar.target = "zfsm://oldlau/tank/copias";
        comprobar(G::isValid("tank/datos", nivelar, siempreExiste, m),
                  "gsa: con conexión que existe, vale");
        comprobar(!G::isValid("tank/datos", nivelar, nuncaExiste, m),
                  "gsa: si la conexión no existe, NO vale");
        comprobar(m.failure == G::Failure::TargetHasNoConnection && m.detail == "oldlau",
                  "gsa: y se nombra la conexión que falta");

        // Y el conjunto.
        G::Schedule rec = base; rec.recursive = true;
        std::vector<G::Entry> juego{{"tank/datos", rec}, {"tank/datos/hijo", base}};
        comprobar(!G::isValidSet(juego, m), "gsa: un hijo bajo una recursiva choca");
        comprobar(m.failure == G::Failure::ClashesWithRecursive && m.dataset == "tank/datos/hijo"
                      && m.detail == "tank/datos",
                  "gsa: y se dice quién con quién");
        comprobar(G::isValidSet({{"tank/datos", base}, {"tank/datos/hijo", base}}, m),
                  "gsa: sin recursiva no chocan");
        comprobar(G::isValidSet({{"tank/datos", rec}, {"tank/otro", base}}, m),
                  "gsa: y un hermano tampoco");
        G::Schedule apagada = base; apagada.enabled = false;
        comprobar(G::isValidSet({{"tank/datos", rec}, {"tank/datos/hijo", apagada}}, m),
                  "gsa: con el hijo apagado no hay choque: no hace instantáneas");
        // Y que «datosviejos» no cuente como hijo de «datos» por empezar igual.
        comprobar(G::isValidSet({{"tank/datos", rec}, {"tank/datosviejos", base}}, m),
                  "gsa: el prefijo no basta, hace falta la barra");

        // --- El destino: solo la URL de un dataset.
        {
            std::string guardado;
            comprobar(G::targetFromUrl("zfsm://unib/sback/copia", guardado, m)
                          && guardado == "zfsm://unib/sback/copia",
                      "gsa: la URL de un dataset se guarda tal cual");
            comprobar(!G::targetFromUrl("unib::sback/copia", guardado, m)
                          && m.failure == G::Failure::MalformedTarget,
                      "gsa: «::» no es un destino");
            comprobar(!G::targetFromUrl("zfsm://unib", guardado, m)
                          && m.failure == G::Failure::MalformedTarget,
                      "gsa: una conexión sola no es un destino");
            comprobar(!G::targetFromUrl("zfsm://unib/sback@ayer", guardado, m),
                      "gsa: un snapshot no es un destino");
            comprobar(!G::targetFromUrl("zfsm://unib/sback+content/x", guardado, m),
                      "gsa: una sección no es un destino");
            comprobar(!G::targetFromUrl("zfsm://unib/sback/*", guardado, m),
                      "gsa: un patrón no es un destino");
            comprobar(!G::targetFromUrl("sback/copia", guardado, m)
                          && m.failure == G::Failure::MalformedTarget,
                      "gsa: un nombre suelto tampoco");
        }

        // --- Qué mandar al nivelar, por guid.
        {
            using S = G::SnapRef;
            using K = G::LevelPlan::Kind;
            const std::vector<S> origen{{"GSA-daily-20261001-000000", "1"},
                                        {"manual", "2"},
                                        {"GSA-daily-20261003-000000", "3"},
                                        {"GSA-daily-20261004-000000", "4"}};
            auto p = G::planLevel(origen, {}, false);
            comprobar(p.kind == K::Full, "nivelar: sin destino, envío completo");

            p = G::planLevel(origen, {{"GSA-daily-20261001-000000", "1"}}, true);
            comprobar(p.kind == K::Incremental && p.base == "GSA-daily-20261001-000000",
                      "nivelar: incremental desde el último común");

            p = G::planLevel(origen, {{"GSA-daily-20261001-000000", "1"},
                                      {"GSA-daily-20261004-000000", "4"}}, true);
            comprobar(p.kind == K::UpToDate, "nivelar: con el último ya allí, no hay nada que mandar");

            // Renombrado en el origen (periodo sin cambios): mismo guid, otro nombre.
            p = G::planLevel(origen, {{"GSA-daily-20261002-000000", "3"}}, true);
            comprobar(p.kind == K::Incremental && p.base == "GSA-daily-20261003-000000",
                      "nivelar: la base se reconoce por guid aunque cambie el nombre");
            comprobar(p.renameOnTarget.size() == 1
                          && p.renameOnTarget[0].first == "GSA-daily-20261002-000000"
                          && p.renameOnTarget[0].second == "GSA-daily-20261003-000000",
                      "nivelar: y el destino toma el nombre del origen");

            // Poda del destino: solo GSA, solo lo que el origen ya no tiene, nunca la base.
            p = G::planLevel(origen, {{"GSA-daily-20260930-000000", "0"},
                                      {"suyo", "9"},
                                      {"GSA-daily-20261003-000000", "3"}}, true);
            comprobar(p.kind == K::Incremental && p.pruneOnTarget.size() == 1
                          && p.pruneOnTarget[0] == "GSA-daily-20260930-000000",
                      "nivelar: se poda en destino el GSA que el origen ya no tiene, no el manual");

            // Lo que el destino tiene por detrás de la base: recv -F lo destruiría.
            p = G::planLevel(origen, {{"GSA-daily-20261001-000000", "1"},
                                      {"cosa-del-destino", "77"}}, true);
            comprobar(p.kind == K::Conflict && p.conflicting.size() == 1
                          && p.conflicting[0] == "cosa-del-destino",
                      "nivelar: un snapshot propio del destino tras la base es un conflicto");
            p = G::planLevel(origen, {{"ajeno", "88"}}, true);
            comprobar(p.kind == K::Conflict, "nivelar: un destino sin nada en común es un conflicto");
            p = G::planLevel(origen, {}, true);
            comprobar(p.kind == K::Conflict && p.conflicting.empty(),
                      "nivelar: un destino que existe sin snapshots también");

            // With bookmarks at the source. Source: @a(t10) destroyed, kept as #a; @c(t30),
            // @d(t40). Target: @old(t5, GSA, gone at the source), @a.
            const std::vector<S> fuente{{"GSA-daily-c", "30", 30}, {"GSA-daily-d", "40", 40}};
            const std::vector<S> marcas{{"a", "10", 10}};
            const std::vector<S> copia{{"GSA-daily-old", "5", 5}, {"GSA-daily-a", "10", 10}};
            p = G::planLevel(fuente, copia, true, marcas);
            comprobar(
                p.kind == K::IncrementalFromBookmark && p.base == "a" && p.bridge == "GSA-daily-c",
                "level: from a bookmark, up to the first snapshot after it");
            comprobar(p.pruneOnTarget.size() == 1 && p.pruneOnTarget[0] == "GSA-daily-old",
                      "level: the base kept by a bookmark is never pruned on the target");
            p = G::planLevel(fuente, copia, true);
            comprobar(p.kind == K::Conflict,
                      "level: without the bookmark, the same target is a conflict");
            // A shared snapshot wins over a bookmark of the same point.
            p = G::planLevel({{"GSA-daily-a", "10", 10}, {"GSA-daily-c", "30", 30}}, copia, true,
                             marcas);
            comprobar(p.kind == K::Incremental && p.base == "GSA-daily-a",
                      "level: a shared snapshot is preferred to a bookmark");
            // Nothing newer than the bookmark at the source: nothing to send.
            p = G::planLevel({{"GSA-daily-viejo", "3", 3}}, copia, true, marcas);
            comprobar(p.kind == K::UpToDate, "level: nothing after the bookmark, up to date");
            // Without txg there is no order: straight to the newest.
            p = G::planLevel({{"GSA-daily-c", "30"}, {"GSA-daily-d", "40"}}, copia, true,
                             {{"a", "10"}});
            comprobar(p.kind == K::IncrementalFromBookmark && p.bridge == "GSA-daily-d",
                      "level: without txg, from the bookmark to the newest");
            // A target snapshot after the base that the source does not have: still a conflict.
            p = G::planLevel(fuente, {{"GSA-daily-a", "10", 10}, {"mio", "99", 99}}, true, marcas);
            comprobar(p.kind == K::Conflict && p.base == "a" && p.conflicting.size() == 1,
                      "level: a snapshot of the target after the bookmark base is a conflict");
            comprobar(
                G::parseBookmarkRefs("p/d#a\t10\t10\t1700\np/x#b\t11\t11\t1\n", "p/d").size() == 1
                    && G::parseSnapRefs("p/d@s\t7\t42\n", "p/d")[0].txg == 42
                    && G::parseSnapRefs("p/d@s\t7\n", "p/d")[0].guid == "7",
                "level: guids and txgs read, with or without the third column");
        }

        // --- La poda por clase, con la base protegida.
        {
            const std::vector<std::string> n{"GSA-daily-20261003-000000", "GSA-daily-20261001-000000",
                                             "GSA-hourly-20261001-010000", "manual",
                                             "GSA-daily-20261002-000000", "GSA-daily-roto"};
            auto p = G::planPrune(n, "daily", 1, "");
            comprobar(p.destroy.size() == 2 && p.destroy[0] == "GSA-daily-20261001-000000"
                          && p.destroy[1] == "GSA-daily-20261002-000000" && !p.keptBase,
                      "podar: los más viejos POR EL NOMBRE, solo de esa clase");
            p = G::planPrune(n, "daily", 1, "GSA-daily-20261001-000000");
            comprobar(p.destroy.size() == 1 && p.destroy[0] == "GSA-daily-20261002-000000"
                          && p.keptBase,
                      "podar: la base de la nivelación no se borra, y se dice");
            comprobar(G::planPrune(n, "daily", 3, "").destroy.empty(),
                      "podar: dentro de la retención no se borra nada");
            comprobar(G::planPrune(n, "daily", 0, "").destroy.empty(),
                      "podar: retención 0 es «clase sin programar», no «bórralas todas»");
            // Several protected: this machine's own base and another machine's pulled base.
            p = G::planPrune(
                n, "daily", 1,
                std::set<std::string>{"GSA-daily-20261001-000000", "GSA-daily-20261002-000000"});
            comprobar(p.destroy.empty() && p.kept.size() == 2,
                      "prune: no protected snapshot is destroyed, and each one is said");

            // Which snapshots a pulling machine holds, from `zfs holds -H`.
            const std::string holds =
                "tank/a@GSA-daily-1\tzfsmgr-pull:uid1:back/a\tThu Oct 22 10:00 2026\n"
                "tank/a@GSA-daily-2\tkeep\tThu Oct 22 10:00 2026\n"
                "tank/a/hijo@GSA-daily-3\tzfsmgr-pull:uid2:back/a\tThu Oct 22 10:00 2026\n"
                "tank/ab@GSA-daily-4\tzfsmgr-pull:uid3:back/ab\tThu Oct 22 10:00 2026\n";
            comprobar(
                G::heldByPullers(holds, "tank/a", false) == std::set<std::string>{"GSA-daily-1"},
                "pull holds: only zfsmgr-pull tags, only that dataset");
            comprobar(G::heldByPullers(holds, "tank/a", true)
                          == std::set<std::string>{"GSA-daily-1", "GSA-daily-3"},
                      "pull holds: recursive counts a descendant's hold, not a sibling's");
            igual(G::newestOfClass(n, "daily"), "GSA-daily-20261003-000000",
                  "gsa: el más nuevo de la clase, por el nombre");
            igual(G::newestOfClass(n, "weekly"), "", "gsa: sin ninguno de la clase, vacío");
        }

        // --- El estado y el veredicto del arranque.
        {
            G::ConnectionState c;
            std::string err;
            comprobar(G::parseState(R"({"last_pass":1000,"now":1100,"datasets":{
                "tank/a":{"destination":"unib::b/a","level":true,
                          "snapshot":{"name":"GSA-daily-x","time":990,"ok":true},
                          "level_result":{"time":995,"ok":false,"error_code":"text","error_args":["no se pudo conectar"]}},
                "tank/b":{"snapshot":{"ok":true}}}})", c, err),
                      "estado: se lee", err);
            comprobar(c.datasets.size() == 2 && !c.stale, "estado: dos datasets, el hilo vive");
            comprobar(c.datasets[0].failedStep == "level"
                          && c.datasets[0].error == "no se pudo conectar",
                      "estado: el fallo de nivelación, con su motivo");
            comprobar(c.datasets[1].failedStep.empty(), "estado: el otro en verde");

            std::vector<std::pair<std::string, G::DatasetState>> mal;
            std::vector<const G::ConnectionState*> sin;
            c.connection = "fc16";
            comprobar(G::summarize({c}, mal, sin) == G::Verdict::WithErrors && mal.size() == 1
                          && mal[0].first == "fc16",
                      "veredicto: con un fallo");

            G::ConnectionState vacia;
            comprobar(G::parseState(R"({"last_pass":0,"now":5,"datasets":{}})", vacia, err),
                      "estado: sin programaciones se lee");
            comprobar(!vacia.stale, "estado: sin programaciones no hay hilo que vigilar");
            G::ConnectionState caida;
            caida.connection = "unib";
            caida.whyNotChecked = "apagada";
            comprobar(G::summarize({vacia, caida}, mal, sin) == G::Verdict::NoSchedules
                          && sin.size() == 1,
                      "veredicto: sin programaciones, y la que no contestó aparte");

            G::ConnectionState verde;
            comprobar(G::parseState(R"({"last_pass":1000,"now":1100,"datasets":{"t/a":{}}})",
                                    verde, err),
                      "estado: uno sin incidencias");
            comprobar(G::summarize({verde}, mal, sin) == G::Verdict::AllGreen, "veredicto: en verde");

            G::ConnectionState parada;
            comprobar(G::parseState(R"({"last_pass":1000,"now":5000,"datasets":{"t/a":{}}})",
                                    parada, err),
                      "estado: hilo parado se lee");
            comprobar(parada.stale && G::summarize({parada}, mal, sin) == G::Verdict::WithErrors
                          && mal[0].second.failedStep == "scheduler",
                      "veredicto: un planificador que no pasa es un fallo");
            comprobar(!G::parseState("no es json", parada, err), "estado: basura no se lee");
        }

        // --- Los mensajes del agente como códigos.
        {
            namespace AM = zfsmgr::base::agentmsg;
            namespace I = zfsmgr::base::i18n;
            igual(AM::inEnglish("gsa_covered_by_recursive", {"t/a/b", "t/a"}),
                  "t/a/b is covered by the recursive schedule of t/a; run it there",
                  "agente: la frase inglesa con sus argumentos en su sitio");
            igual(AM::inEnglish("no_existe", {"x"}), "", "agente: un código desconocido no da frase");
            comprobar(!AM::isKnown("no_existe") && AM::isKnown("usage"), "agente: se sabe cuáles hay");
            const std::string antes = I::language();
            I::setLanguage("es");
            igual(AM::inClientLanguage("gsa_no_schedule", {"tank/x"}),
                  "tank/x no tiene ninguna programación activada", "agente: en castellano");
            I::setLanguage("en");
            igual(AM::inClientLanguage("gsa_no_schedule", {"tank/x"}),
                  "tank/x has no schedule enabled", "agente: en inglés");
            igual(AM::render("no_existe", {"a", "b"}), "no_existe: a, b",
                  "agente: un código que este cliente no conoce sale con sus argumentos");
            igual(AM::render("text", {"cannot open 'x'"}), "cannot open 'x'",
                  "agente: el texto de zfs sale tal cual");
            I::setLanguage(antes);
            igual(AM::inEnglish("usage", {}), "usage: ",
                  "agente: un argumento que falta queda vacío, no rompe la frase");
        }

        // --- Cuándo lanzar una nivelación.
        {
            using A = G::LevelAction;
            G::LevelTrigger t;
            comprobar(G::decideLevel(t) == A::Nothing, "nivelar: sin nivelar puesto, nada");
            t.levelOn = true;
            comprobar(G::decideLevel(t) == A::Start, "nivelar: la primera vez, sí");
            t.hasPrevious = true;
            t.previousOk = true;
            comprobar(G::decideLevel(t) == A::Nothing, "nivelar: tras una buena y sin nada nuevo, nada");
            t.newSnapshot = true;
            comprobar(G::decideLevel(t) == A::Start, "nivelar: con un snapshot nuevo, sí");
            t.jobActive = true;
            comprobar(G::decideLevel(t) == A::Wait, "nivelar: con un trabajo en marcha, nunca otro");
            t = G::LevelTrigger{};
            t.levelOn = t.hasPrevious = true;
            t.prunedSource = true;
            comprobar(G::decideLevel(t) == A::Start, "nivelar: tras podar el origen, para podar el destino");
            t.prunedSource = false;
            t.previousOk = false;
            comprobar(G::decideLevel(t) == A::Start, "nivelar: una fallida se reintenta sola");
            t.previousCancelled = true;
            comprobar(G::decideLevel(t) == A::Nothing, "nivelar: una cancelada NO se reintenta sola");
            t.forced = true;
            comprobar(G::decideLevel(t) == A::Start, "nivelar: con schedule run, sí");
            t.forced = false;
            t.newSnapshot = true;
            comprobar(G::decideLevel(t) == A::Start, "nivelar: una cancelada vuelve con un snapshot nuevo");

            G::ConnectionState c;
            std::string err;
            comprobar(G::parseState(R"({"last_pass":10,"now":20,"datasets":{
                "t/a":{"level_job":{"id":"ab12","state":"running","bytes":4096}},
                "t/b":{"level_result":{"ok":false,"cancelled":true,"error_code":"gsa_cancelled_by_user","error_args":["ab12"]}}}})",
                                    c, err),
                      "estado: con un trabajo en curso y otro cancelado", err);
            comprobar(c.datasets[0].levelJob == "ab12" && c.datasets[0].levelJobState == "running"
                          && c.datasets[0].levelJobBytes == 4096 && c.datasets[0].failedStep.empty(),
                      "estado: en curso no es un fallo, y lleva sus bytes");
            comprobar(c.datasets[1].levelCancelled && c.datasets[1].failedStep == "level",
                      "estado: la cancelada queda en rojo, y se sabe que fue cancelada");
            comprobar(G::levellingsInProgress({c}) == 1, "estado: una nivelación en curso");
        }

        // --- Cómo se enseñan: manuales primero, programadas agrupadas por clase.
        //
        // Punto 6 del backlog. La regla estaba escrita dentro del bucle que pinta el árbol,
        // así que comprobarla exigía una ventana; aquí se comprueba el orden, que es lo
        // pedido, y de paso el intérprete la tiene para cuando liste instantáneas.
        igual(G::snapshotClass("GSA-daily-20260322-000000"), "daily",
              "gsa: la clase va entre el primer y el segundo guion");
        igual(G::snapshotClass("GSA-HOURLY-20260322-120000"), "hourly",
              "gsa: la clase no distingue mayúsculas");
        igual(G::snapshotClass("manual-001"), "",
              "gsa: una manual no tiene clase");
        igual(G::snapshotClass("GSA-20260322-120000"), "20260322",
              "gsa: sin clase en el nombre no se inventa una: se toma lo que hay");

        {
            const auto g = G::groupSnapshots({"manual-001",
                                                  "GSA-daily-20260322-000000",
                                                  "GSA-hourly-20260322-120000",
                                                  "manual-002",
                                                  "GSA-hourly-20260322-130000",
                                                  "GSA-loquesea-20260322-140000"});
            comprobar(g.size() == 4, "gsa: manuales + horarias + diarias + la desconocida");
            igual(g[0].first, "", "gsa: el grupo de las manuales va primero");
            comprobar(g[0].second == std::vector<std::string>{"manual-001", "manual-002"},
                      "gsa: y conserva el orden en que llegaron");
            igual(g[1].first, "hourly", "gsa: de la hora al año, así que horarias antes que diarias");
            comprobar(g[1].second.size() == 2, "gsa: las dos horarias en su grupo");
            igual(g[2].first, "daily", "gsa: y después las diarias");
            igual(g[3].first, "loquesea", "gsa: una clase que no conocemos va al final, no se pierde");
        }
        {
            const auto g = G::groupSnapshots({"GSA-yearly-20260101-000000", "GSA-weekly-20260322-000000"});
            comprobar(g.size() == 2, "gsa: sin manuales no hay grupo vacío por delante");
            igual(g[0].first, "weekly", "gsa: semanal antes que anual aunque llegara después");
        }
        comprobar(G::groupSnapshots({}).empty(), "gsa: sin instantáneas, ningún grupo");
    }

    {
        // Qué sistema corre en el otro extremo.
        //
        // Los casos vienen de ficheros REALES, no inventados: el de Arch es el de
        // `unib.local`, y es el que destapó el defecto. El guion de shell al que esto
        // sustituye —`printf "%s %s" "$NAME" "$VERSION_ID"`— devolvía «Arch Linux » con un
        // espacio de cola, porque Arch no trae `VERSION_ID`, y ese espacio llegaba a la
        // ficha de la conexión.
        namespace SO = zfsmgr::base::osinfo;
        igual(SO::fromOsRelease("NAME=\"Fedora Linux\"\nVERSION_ID=42\n"), "Fedora Linux 42",
              "so: nombre entre comillas y versión suelta");
        igual(SO::fromOsRelease("NAME=\"Arch Linux\"\nID=arch\n"), "Arch Linux",
              "so: sin VERSION_ID no queda espacio de cola (Arch, comprobado en vivo)");
        igual(SO::fromOsRelease("NAME='Gentoo'\n"), "Gentoo",
              "so: las comillas simples también se quitan, que el formato las admite");
        igual(SO::fromOsRelease("NAME=\"Ubuntu\"\r\nVERSION_ID=\"26.04\"\r\n"), "Ubuntu 26.04",
              "so: el retorno de carro no se cuela dentro de la versión");
        igual(SO::fromOsRelease("PRETTY_NAME=\"Algo\"\n"), "",
              "so: sin NAME devuelve vacío, para que quien llame ponga su respaldo");
        igual(SO::fromOsRelease(""), "", "so: fichero vacío, nada que decir");
        // `VERSION` a secas NO es `VERSION_ID`, y el prefijo es el mismo hasta la coma.
        igual(SO::fromOsRelease("NAME=\"Debian\"\nVERSION=\"12 (bookworm)\"\n"), "Debian",
              "so: VERSION no se confunde con VERSION_ID");

        igual(SO::fromSystemProfiler("Software:\n\n    System Software Overview:\n\n"
                                   "      System Version: macOS 15.5 (24F74)\n"
                                   "      Kernel Version: Darwin 24.5.0\n"),
              "macOS 15.5 (24F74)", "so: la versión de macOS sale de su línea");
        igual(SO::fromSystemProfiler("      System Version: uno\n      System Version: dos\n"),
              "uno", "so: la primera, como hacía el head -1");
        igual(SO::fromSystemProfiler("Kernel Version: Darwin 24.5.0\n"), "",
              "so: sin la línea buena, vacío");
    }

    {
        // Matar el árbol de procesos al cancelar.
        //
        // La cadena que motiva esto es la real de una transfer:
        // sh(100) -> sudo(101) -> sh(102) -> zfsmgr-agent(103) -> tar(104). Lo que fallaba
        // antes era quedarse en los hijos directos y dejar vivo el `tar`.
        namespace P = zfsmgr::base;
        const std::string ps =
            "  1 0\n"
            "100 1\n"
            "101 100\n"
            "102 101\n"
            "103 102\n"
            "104 103\n"
            "200 1\n";
        const auto d = P::descendantsOf(100, ps);
        comprobar(d == std::vector<long long>{104, 103, 102, 101},
                  "arbol: la descendencia entera, de hojas a raíz");
        comprobar(P::descendantsOf(104, ps).empty(), "arbol: una hoja no tiene descendencia");
        comprobar(P::descendantsOf(200, ps).empty(), "arbol: un proceso suelto tampoco");
        comprobar(P::descendantsOf(99999, ps).empty(), "arbol: un pid que no está, nada");

        // Más de ocho niveles: el guion de shell que esto sustituye se paraba ahí.
        std::string hondo;
        for (int i = 1; i <= 15; ++i) {
            hondo += std::to_string(1000 + i) + " " + std::to_string(1000 + i - 1) + "\n";
        }
        const auto h = P::descendantsOf(1000, hondo);
        comprobar(h.size() == 15, "arbol: quince niveles, no se para en el octavo");
        igual(std::to_string(h.front()), "1015", "arbol: y el más hondo va el primero");

        // Dos ramas del mismo padre: las dos caen, y el nivel de abajo antes que el de arriba.
        const auto r = P::descendantsOf(1, "1 0\n10 1\n11 1\n20 10\n");
        comprobar(r.size() == 3, "arbol: las dos ramas");
        igual(std::to_string(r.front()), "20", "arbol: el nieto antes que los hijos");

        // Un ciclo no cuelga. No pasa en un árbol de procesos de verdad, pero la salida de
        // `ps` la escribe otro programa y no se le cree a ciegas.
        const auto c = P::descendantsOf(5, "5 6\n6 5\n");
        comprobar(c.size() == 1, "arbol: un ciclo se recorre una vez y para");

        comprobar(P::descendantsOf(1, "cabecera que no son numeros\n\n").empty(),
                  "arbol: una salida que no es la esperada no inventa procesos");
    }

    {
        // Con quién puede hablar el daemon de una máquina.
        namespace PE = zfsmgr::base::peers;

        // El listado. La línea SELF es la que faltaba, y su ausencia es un fallo mudo: sin
        // ella la nivelación GSA contra un dataset de la propia máquina no se ejecuta nunca.
        const PE::View v = PE::parse("SELF\tlocal\n"
                                        "unibody\tunib.local\t47653\tuid-u\n"
                                        "oldlau\toldlau.local\t47653\tuid-o\n");
        igual(v.self, "local", "peers: quién dice ser la máquina");
        comprobar(v.pares.size() == 2, "peers: los dos pares");
        igual(v.pares[0].id, "unibody", "peers: el primero");
        igual(std::to_string(v.pares[1].puerto), "47653", "peers: el puerto llega como número");

        // Sin línea SELF, el self queda vacío en vez de descuadrar la tabla.
        const PE::View sinSelf = PE::parse("unibody\tunib.local\t47653\tuid-u\n");
        comprobar(sinSelf.self.empty(), "peers: sin SELF, vacío y no un par inventado");
        comprobar(sinSelf.pares.size() == 1, "peers: y el par se lee igual");

        comprobar(PE::parse("").pares.empty(), "peers: salida vacía, ningún par");

        // La composición de la entrega.
        auto perfil = [](const std::string& id, bool conTls) {
            zfsmgr::base::ConnectionProfile p;
            p.id = id;
            p.name = id;
            p.host = id + ".local";
            p.connType = "SSH";
            if (conTls) {
                p.daemonTlsServerCertPem = "S";
                p.daemonTlsClientCertPem = "C";
                p.daemonTlsClientKeyPem = "K";
            }
            return p;
        };
        const std::vector<zfsmgr::base::ConnectionProfile> tres = {
            perfil("local", true), perfil("unibody", true), perfil("oldlau", true)};

        const PE::Handover e1 = PE::composeHandover(tres, "local", "uid-de-local", "fc16");
        comprobar(e1.ok(), "peers: se puede entregar");
        comprobar(e1.names.size() == 2, "peers: van las OTRAS dos, no la de destino");
        comprobar(!e1.payloadB64.empty(), "peers: hay carga");
        {
            // La carga tiene que llevar `self` con el nombre del DESTINO: es lo único que esa
            // máquina no puede averiguar por su cuenta.
            std::string json;
            comprobar(zfsmgr::base::base64Decode(e1.payloadB64, json), "peers: la carga es base64");
            comprobar(json.find("\"self\"") != std::string::npos, "peers: la carga trae self");
            comprobar(json.find("local") != std::string::npos, "peers: y es el destino");
            comprobar(json.find("\"local\",\"") == std::string::npos
                          || json.find("unibody") != std::string::npos,
                      "peers: con los pares dentro");
        }

        {
            // --- La IDENTIDAD de maquina viaja junto al nombre.
            //
            // El nombre es una etiqueta de quien mira: `local` es una maquina distinta
            // segun quien pregunte, y la misma maquina aparece como «unib» en una lista y
            // «unibody» en otra. El uid no depende de nadie, y es lo que permite que el
            // daemon conteste «¿este destino soy yo?» sin fiarse de lo que le contaron.
            std::string json;
            comprobar(zfsmgr::base::base64Decode(e1.payloadB64, json), "peers: la carga es base64");
            comprobar(json.find("\"self_uid\"") != std::string::npos,
                      "peers: la carga trae el uid del destino");
            comprobar(json.find("uid-de-local") != std::string::npos,
                      "peers: y es el que se le pasó");
            // Y el de CADA par, que es lo que convierte un nombre en una identidad al otro
            // lado: sin esto el daemon tiene el nombre y nada con que contrastarlo.
            comprobar(json.find("\"uid\"") != std::string::npos,
                      "peers: cada par lleva el suyo");
        }
        {
            // Un uid vacío NO es un error: una conexión que no se ha refrescado nunca no lo
            // tiene, y la entrega tiene que funcionar igual —al otro lado se decidirá por el
            // nombre, como siempre—. Exigirlo convertiria una mejora en un bloqueo.
            const PE::Handover sinUid = PE::composeHandover(tres, "local", "", "fc16");
            comprobar(sinUid.ok(), "peers: sin uid se entrega igual");
            std::string json;
            comprobar(zfsmgr::base::base64Decode(sinUid.payloadB64, json),
                      "peers: y la carga sigue siendo válida");
            comprobar(json.find("\"self_uid\"") != std::string::npos,
                      "peers: con el campo presente aunque vacío");
        }
        {
            // El analizador de `--dump-peers`: cuatro columnas, la cuarta el uid.
            const PE::View nueva = PE::parse(
                "SELF\tlocal\nSELF_UID\tuid-1\nunibody\tunib\t47653\tuid-2\n");
            igual(nueva.self, "local", "peers: lee el self");
            igual(nueva.selfUid, "uid-1", "peers: lee el self_uid");
            comprobar(nueva.pares.size() == 1, "peers: y el par");
            igual(nueva.pares[0].uid, "uid-2", "peers: con su uid");

            const PE::View corta = PE::parse("SELF\tlocal\nunibody\tunib\t47653\n");
            comprobar(corta.pares.empty(), "peers: una línea sin uid no es un par");
        }

        {
            // --- «¿Este destino soy yo?», que es de lo que depende que un envio salga por
            // la red o se quede en casa.
            auto par = [](const char* id, const char* uid) {
                PE::Peer p; p.id = id; p.host = "h"; p.puerto = 47653; p.uid = uid; return p;
            };
            PE::SelfMatch m;
            m.selfName = "local";
            m.selfUid = "UID-A";
            m.realUid = "uid-a";
            m.peers = {par("mmela", "uid-b"), par("unib", "uid-c")};

            // Por el nombre con el que me entregaron las credenciales, comprobando el uid.
            comprobar(PE::destinationIsSelf("local", m), "soy-yo: el nombre entregado y el uid cuadran");
            comprobar(PE::destinationIsSelf("LOCAL", m), "soy-yo: sin distinguir mayusculas");
            comprobar(!PE::destinationIsSelf("mmela", m), "soy-yo: otro par no soy yo");
            comprobar(!PE::destinationIsSelf("", m), "soy-yo: el vacio no es nadie");

            // **El caso que arregla el defecto.** Un cliente escribio la programacion
            // llamando a esta maquina «fc16»; otro le entrego las credenciales llamandola
            // «local». Por nombre no coincidian y el envio salia por la red hacia si misma.
            PE::SelfMatch n = m;
            n.peers.push_back(par("fc16", "uid-a"));
            comprobar(PE::destinationIsSelf("fc16", n),
                      "soy-yo: un par cuyo uid es el mio SOY YO, se llame como se llame");

            // Y al reves: un par que se llama como yo pero es OTRA maquina no soy yo. Pasa
            // con dos equipos que el usuario llama igual en configuraciones distintas.
            PE::SelfMatch o = m;
            o.peers.push_back(par("local", "uid-z"));
            comprobar(!PE::destinationIsSelf("local", o),
                      "soy-yo: mismo nombre y otro uid NO soy yo");

            // Sin uid, el nombre NO basta: decide la identidad de la maquina.
            PE::SelfMatch sinUid;
            sinUid.selfName = "local";
            sinUid.peers = {par("mmela", "")};
            comprobar(!PE::destinationIsSelf("local", sinUid),
                      "soy-yo: sin ningun uid no se decide por el nombre");

            // Sin nada de nada no se afirma nada: mejor no nivelar que nivelar al sitio
            // equivocado.
            PE::SelfMatch nada;
            comprobar(!PE::destinationIsSelf("local", nada), "soy-yo: sin datos, no");
        }

        {
            // --- The client's Local connection goes with the client's network name.
            //
            // Its profile says 127.0.0.1; handed over like that, the target dialled itself and
            // its levelling failed with «the daemon certificate is not the expected one».
            zfsmgr::base::ConnectionProfile yo = perfil("local", true);
            yo.connType = "Local";
            yo.host = "127.0.0.1";
            const std::vector<zfsmgr::base::ConnectionProfile> conLocal = {yo,
                                                                           perfil("unib", true)};
            const PE::Handover h = PE::composeHandover(conLocal, "unib", "uid-u", "fc16");
            std::string json;
            comprobar(zfsmgr::base::base64Decode(h.payloadB64, json), "peers local: base64");
            comprobar(json.find("\"host\":\"fc16\"") != std::string::npos,
                      "peers local: goes with the client's name");
            comprobar(json.find("\"id\":\"fc16\"") != std::string::npos,
                      "peers local: and under it, not as «local»");
            comprobar(std::find(h.names.begin(), h.names.end(), "fc16") != h.names.end(),
                      "peers local: listed under that name");
            comprobar(json.find("127.0.0.1") == std::string::npos,
                      "peers local: never as 127.0.0.1");
            igual(h.localName, std::string("local"),
                  "peers local: reported, to warn about listening");

            // --- The PULL credential.
            comprobar(PE::pullerMayCall("--zfs-send-stream", {"p/d@s", "", "-wLec"})
                          && PE::pullerMayCall("--dump-zfs-list-all", {"p/d"})
                          && PE::pullerMayCall("--health", {}),
                      "pull credential: may look and send");
            comprobar(PE::pullerMayCall("--mutate-zfs-hold", {"zfsmgr-pull:u:back/d", "p/d@s"})
                          && !PE::pullerMayCall("--mutate-zfs-release", {"keep", "p/d@s"})
                          && !PE::pullerMayCall("--mutate-zfs-hold", {"zfsmgr-pull:x"}),
                      "pull credential: holds only its own tags");
            comprobar(
                PE::pullerMayCall("--mutate-zfs-bookmark", {"p/d@s", "p/d#zfsmgr-pull:u:back:d"})
                    && PE::pullerMayCall("--mutate-zfs-destroy",
                                         {"p/d#zfsmgr-pull:u:back:d", "0", ""})
                    && PE::pullerMayCall("--dump-zfs-bookmark-guids", {"p/d"}),
                "pull credential: makes and drops its own bookmark");
            comprobar(
                !PE::pullerMayCall("--mutate-zfs-bookmark", {"p/d@s", "p/d#otra"})
                    && !PE::pullerMayCall("--mutate-zfs-destroy", {"p/d#otra", "0", ""})
                    && !PE::pullerMayCall("--mutate-zfs-destroy", {"p/d#zfsmgr-pull:u:d", "1", ""})
                    && !PE::pullerMayCall("--mutate-zfs-destroy", {"p/d#zfsmgr-pull:u:d", "0", "r"})
                    && !PE::pullerMayCall("--mutate-zfs-destroy", {"p/d@zfsmgr-pull:u:d", "0", ""})
                    && !PE::pullerMayCall("--mutate-zfs-destroy", {"p/d", "0", ""}),
                "pull credential: no other bookmark, no flags, no snapshot or dataset");
            igual(zfsmgr::base::gsa::pullBookmarkName("u1", "back/user/srvs"),
                  std::string("zfsmgr-pull:u1:back:user:srvs"), "pull bookmark: its name");
            igual(zfsmgr::base::gsa::pullTagOfBookmark("zfsmgr-pull:u1:back:user:srvs"),
                  std::string("zfsmgr-pull:u1:back/user/srvs"), "pull bookmark: back to the tag");
            igual(zfsmgr::base::gsa::levelBookmarkName("zfsm://fc16/back/user/git"),
                  std::string("zfsmgr-level:fc16:back:user:git"), "level bookmark: its name");
            igual(zfsmgr::base::gsa::levelBookmarkName("zfsm://mi pc/back/x"),
                  std::string("zfsmgr-level:mi_pc:back:x"), "level bookmark: no spaces");
            comprobar(zfsmgr::base::gsa::levelBookmarkName("fc16:back/x").empty(),
                      "level bookmark: only for a dataset URL");
            comprobar(zfsmgr::base::gsa::pullTagOfBookmark("otra").empty()
                          && zfsmgr::base::gsa::pullTagOfBookmark("zfsmgr-pull:u1").empty(),
                      "pull bookmark: anything else is not one");
            for (const char* v : {"--mutate-zfs-rollback", "--mutate-zfs-generic",
                                  "--mutate-zpool-generic", "--job-submit", "--mutate-set-peers",
                                  "--zfs-send-to-peer-async", "--mutate-remove-tree"}) {
                comprobar(!PE::pullerMayCall(v, {"zfsmgr-pull:x", "p/d"}),
                          std::string("pull credential: never ") + v);
            }
            std::string cert;
            std::string clave;
            comprobar(PE::parsePullCredential(
                          "__ZFSMGR_TLS_BEGIN__:/etc/zfsmgr/tls/puller.crt\n-----BEGIN "
                          "CERTIFICATE-----\nAAA\n-----END CERTIFICATE-----\n"
                          "__ZFSMGR_TLS_END__:/etc/zfsmgr/tls/puller.crt\n"
                          "__ZFSMGR_TLS_BEGIN__:/etc/zfsmgr/tls/puller.key\n-----BEGIN "
                          "PRIVATE KEY-----\nBBB\n-----END PRIVATE KEY-----\n"
                          "__ZFSMGR_TLS_END__:/etc/zfsmgr/tls/puller.key\n",
                          cert, clave)
                          && cert.find("AAA") != std::string::npos
                          && clave.find("BBB") != std::string::npos,
                      "pull credential: read from the markers");
            comprobar(!PE::parsePullCredential("__ZFSMGR_TLS_BEGIN__:/x/puller.crt\nX\n"
                                               "__ZFSMGR_TLS_END__:/x/puller.crt\n",
                                               cert, clave),
                      "pull credential: half of it is none");
            {
                // To «mbp»: unib has a pull credential, the client's Local one does not.
                const std::map<std::string, std::pair<std::string, std::string>> soloUnib = {
                    {"unib", {"PULLCERT", "PULLKEY"}}};
                const PE::Handover h =
                    PE::composeHandover(conLocal, "mbp", "uid-m", "fc16", &soloUnib);
                std::string json;
                comprobar(zfsmgr::base::base64Decode(h.payloadB64, json)
                              && json.find("PULLCERT") != std::string::npos
                              && json.find("\"role\":\"pull\"") != std::string::npos,
                          "pull handover: the pull credential and its role");
                comprobar(json.find("\"client_cert_pem\":\"C\"") == std::string::npos,
                          "pull handover: never a full credential", json.substr(0, 300));
                comprobar(h.withoutPullCredential == std::vector<std::string>{"fc16"},
                          "pull handover: one without a pull credential is left out, and said");
            }

            // Without a name for the client's machine it is left out, not handed over wrong.
            const PE::Handover sinNombre = PE::composeHandover(conLocal, "unib", "uid-u", "");
            igual(PE::labelOf(sinNombre.failure), PE::labelOf(PE::Failure::NoTlsMaterial),
                  "peers local: without a name, nothing usable to hand over");
            comprobar(sinNombre.localName.empty(), "peers local: and not reported");
        }

        {
            // --- The agent's schedule properties grouped by dataset.
            namespace G = zfsmgr::base::gsa;
            const auto g = G::groupProperties(
                "tank/a\torg.zfsmgr:schedule-daily\t7\tlocal\n"
                "tank/a\torg.zfsmgr:schedule-enabled\ton\tlocal\n"
                "tank/a/b\torg.zfsmgr:schedule-daily\t7\tinherited from tank/a\n"
                "tank/c\torg.zfsmgr:schedule-target\t-\tlocal\n");
            comprobar(g.size() == 1 && g.count("tank/a") == 1 && g.at("tank/a").size() == 2,
                      "group properties: own values only, by dataset");
            comprobar(g.count("tank/a/b") == 0,
                      "group properties: an inherited one is the parent's");
            comprobar(g.count("tank/c") == 0, "group properties: «-» is no value");
            // A RECEIVED schedule came inside a `send -R` and the daemon never runs it
            // (back/user/srvs on fc16, 2026-10-22).
            const auto r = G::groupProperties(
                "back/srvs\torg.zfsmgr:schedule-enabled\ton\treceived\n"
                "back/srvs\torg.zfsmgr:schedule-daily\t7\treceived\n");
            comprobar(r.empty(), "group properties: a received schedule is not one");
            comprobar(G::scheduleProperties().size() == 10
                          && G::scheduleProperties().front() == "org.zfsmgr:schedule-enabled"
                          && G::scheduleProperties().back() == "org.zfsmgr:schedule-origin",
                      "schedule properties: the ten, full names, the origin included");

            // --- Pulling: schedule-origin.
            const auto existe = [](const std::string& c) { return c == "unib"; };
            G::Schedule t;
            t.enabled = true;
            t.daily = 30;
            t.origin = "zfsm://unib/ppal/user/srvs";
            G::Reason m;
            comprobar(G::isValid("back/srvs", t, existe, m), "pull: a valid origin");
            G::Reason ida;
            G::Schedule vuelta;
            comprobar(G::fromProperties(G::toProperties(t), vuelta, ida)
                          && vuelta.origin == t.origin && vuelta.daily == 30,
                      "pull: the origin survives properties and back");
            G::Schedule mal = t;
            mal.origin = "unib::ppal/x";
            comprobar(!G::isValid("back/srvs", mal, existe, m)
                          && m.failure == G::Failure::MalformedOrigin,
                      "pull: the origin is a zfsm:// URL");
            mal = t;
            mal.origin = "zfsm://nadie/p/d";
            comprobar(!G::isValid("back/srvs", mal, existe, m)
                          && m.failure == G::Failure::OriginHasNoConnection,
                      "pull: the origin's connection must exist");
            mal = t;
            mal.level = true;
            mal.target = "zfsm://unib/p/d";
            comprobar(
                !G::isValid("back/srvs", mal, existe, m) && m.failure == G::Failure::OriginWithPush,
                "pull: a dataset that pulls does not push too");
            mal = t;
            mal.recursive = true;
            comprobar(!G::isValid("back/srvs", mal, existe, m)
                          && m.failure == G::Failure::OriginRecursive,
                      "pull: no --recursive, the tree follows the source");
            mal = t;
            mal.daily = 0;
            comprobar(!G::isValid("back/srvs", mal, existe, m)
                          && m.failure == G::Failure::EnabledWithNoRetention,
                      "pull: some retention to keep what arrives");

            G::Schedule propia;
            propia.enabled = true;
            propia.daily = 7;
            comprobar(!G::isValidSet({{"back/srvs", t}, {"back/srvs/Correo", propia}}, m)
                          && m.failure == G::Failure::ClashesWithPull
                          && m.dataset == "back/srvs/Correo" && m.detail == "back/srvs",
                      "pull: no schedule of its own inside a dataset that pulls");
            propia.recursive = true;
            comprobar(!G::isValidSet({{"back", propia}, {"back/srvs", t}}, m),
                      "pull: nor a recursive one above it");
            propia.recursive = false;
            comprobar(G::isValidSet({{"back", propia}, {"back/srvs", t}}, m),
                      "pull: a non-recursive one above it is fine");
            comprobar(G::isValidSet({{"back/a", t}, {"back/b", t}}, m),
                      "pull: two datasets pulling the same origin");

            igual(G::pullTargetFor("ppal/srvs", "ppal/srvs", "back/srvs"), "back/srvs",
                  "pull: the origin lands on this dataset");
            igual(G::pullTargetFor("ppal/srvs", "ppal/srvs/Correo/2024", "back/srvs"),
                  "back/srvs/Correo/2024", "pull: a descendant, on the same path below");
            igual(G::pullTargetFor("ppal/srvs", "ppal/srvsx", "back/srvs"), "",
                  "pull: a sibling with the same prefix is not below it");
        }

        {
            // --- Reads the agent never serves from its cache.
            namespace RQ = zfsmgr::commands::requests;
            comprobar(RQ::mustBeReadFresh(RQ::datasetProperty("keystatus", "tank/cif")),
                      "fresh: whether a key is loaded");
            comprobar(RQ::mustBeReadFresh(RQ::datasetProperty("mounted", "tank/d")),
                      "fresh: whether it is mounted");
            comprobar(!RQ::mustBeReadFresh(RQ::datasetProperty("compression", "tank/d")),
                      "fresh: an ordinary property may come from the cache");
        }

        {
            // --- Opening secrets in parallel, and the memory of what was opened.
            using zfsmgr::base::SecretCipher;
            std::vector<std::string> cifrados;
            std::string err;
            for (int i = 0; i < 6; ++i) {
                std::string c;
                comprobar(
                    SecretCipher::encryptEncv1("valor-" + std::to_string(i), "maestra-p", c, err),
                    "parallel: encrypts");
                cifrados.push_back(c);
            }
            cifrados.push_back(cifrados.front());  // a repeated one is opened once
            cifrados.push_back("not-encrypted");   // and plain text is left alone
            SecretCipher::openInParallel(cifrados, "maestra-p");
            bool todos = true;
            for (int i = 0; i < 6; ++i) {
                std::string claro;
                todos = todos && SecretCipher::decryptEncv1(cifrados[i], "maestra-p", claro, err)
                        && claro == "valor-" + std::to_string(i);
            }
            comprobar(todos, "parallel: each value opens to its own plaintext");
            std::string claro;
            comprobar(!SecretCipher::decryptEncv1(cifrados[0], "otra-maestra", claro, err)
                          && claro.empty(),
                      "parallel: what is remembered never opens with another master");
        }

        {
            // --- What `destroy ds+content/<rel>` may delete.
            namespace AV = zfsmgr::commands::advanced;
            // The source of `fromdir --delete-source`: absolute, clean, and not the root
            // or a first-level directory.
            igual(AV::treeRemovalRefusal("/srv/fotos"), std::string(),
                  "un directorio de segundo nivel");
            igual(AV::treeRemovalRefusal("/srv"), std::string("remove_tree_too_high"), "/srv no");
            igual(AV::treeRemovalRefusal("/"), std::string("remove_tree_too_high"), "la raiz no");
            igual(AV::treeRemovalRefusal("/srv/../etc"), std::string("remove_tree_not_absolute"),
                  "con .. no");
            igual(AV::treeRemovalRefusal("srv/fotos"), std::string("remove_tree_not_absolute"),
                  "relativa no");
            comprobar(AV::argvRemoveTree("/home").empty(), "sin argv para lo que se rechaza");
            igual(AV::contentRemovalRefusal("fotos/a.jpg"), std::string(),
                  "content removal: a file inside");
            igual(AV::contentRemovalRefusal("dir/"), std::string(),
                  "content removal: a directory with a trailing slash");
            igual(AV::contentRemovalRefusal(""), std::string("remove_dataset_root"),
                  "content removal: never the root");
            igual(AV::contentRemovalRefusal("/"), std::string("remove_dataset_root"),
                  "content removal: nor written as «/»");
            igual(AV::contentRemovalRefusal("a/../../etc"), std::string("bad_relative_part"),
                  "content removal: nothing that climbs out");
            igual(AV::contentRemovalRefusal(".."), std::string("bad_relative_part"),
                  "content removal: nor «..» alone");
            igual(AV::contentRemovalRefusal("/etc/passwd"), std::string("bad_relative_part"),
                  "content removal: nothing absolute");
            igual(AV::contentRemovalRefusal(".zfs/snapshot/s/a"), std::string("remove_in_zfs_dir"),
                  "content removal: nothing under .zfs");
            igual(AV::contentRemovalRefusal("sub/.zfs"), std::string(),
                  "content removal: a «.zfs» deeper down is an ordinary name");
            igual(AV::contentRemovalRefusal("a..b"), std::string(),
                  "content removal: «..» inside a name is not climbing");
            comprobar(AV::argvRemoveContent("tank/d", "/tank/d", "../x", true).empty(),
                      "content removal: no argv for a refused path");
            const std::vector<std::string> esperado = {"--mutate-remove-content", "tank/d",
                                                       "/tank/d", "a/b", "1"};
            comprobar(AV::argvRemoveContent("tank/d", "/tank/d", "a/b", true) == esperado,
                      "content removal: the argv");
        }

#ifndef _WIN32
        {
            // --- When the next period starts: what the status area shows as «next».
            namespace G = zfsmgr::base::gsa;
            const std::string tzPrevia = std::getenv("TZ") ? std::getenv("TZ") : "";
            setenv("TZ", "Europe/Madrid", 1);
            tzset();
            auto local = [](int y, int mo, int d, int h, int mi) {
                std::tm tmv{};
                tmv.tm_year = y - 1900;
                tmv.tm_mon = mo - 1;
                tmv.tm_mday = d;
                tmv.tm_hour = h;
                tmv.tm_min = mi;
                tmv.tm_isdst = -1;
                return static_cast<long long>(std::mktime(&tmv));
            };
            const long long martes = local(2026, 10, 13, 9, 30);  // a Tuesday
            comprobar(G::nextPeriodStart("hourly", martes) == local(2026, 10, 13, 10, 0),
                      "next period: hourly, the next full hour");
            comprobar(G::nextPeriodStart("daily", martes) == local(2026, 10, 14, 0, 0),
                      "next period: daily, next midnight");
            comprobar(G::nextPeriodStart("weekly", martes) == local(2026, 10, 19, 0, 0),
                      "next period: weekly, next Monday (ISO week)");
            comprobar(G::nextPeriodStart("weekly", local(2026, 10, 25, 23, 0))
                          == local(2026, 10, 26, 0, 0),
                      "next period: weekly from a Sunday, across the clock change, is Monday");
            comprobar(G::nextPeriodStart("monthly", martes) == local(2026, 11, 1, 0, 0),
                      "next period: monthly");
            comprobar(G::nextPeriodStart("yearly", martes) == local(2027, 1, 1, 0, 0),
                      "next period: yearly");
            comprobar(G::nextPeriodStart("hourly", local(2026, 12, 31, 23, 59))
                          == local(2027, 1, 1, 0, 0),
                      "next period: hourly across the new year");
            if (tzPrevia.empty()) {
                unsetenv("TZ");
            } else {
                setenv("TZ", tzPrevia.c_str(), 1);
            }
            tzset();

            G::ConnectionState a, b;
            a.connection = "unib";
            b.connection = "fc16";
            G::DatasetState d1, d2, d3;
            d1.dataset = "ppal/x";
            d1.next = 300;
            d2.dataset = "ppal/y";  // unknown: never the soonest
            d3.dataset = "back/z";
            d3.next = 200;
            a.datasets = {d1, d2};
            b.datasets = {d3};
            std::string c, d;
            comprobar(G::soonestNext({a, b}, c, d) == 200 && c == "fc16" && d == "back/z",
                      "soonest next: the earliest, with its connection and dataset");
            comprobar(G::soonestNext({}, c, d) == 0 && c.empty(), "soonest next: none, 0");
        }
#endif

        {
            // --- A schedule's target as the machine that runs it reads it.
            namespace G = zfsmgr::base::gsa;
            const std::string t0 = "zfsm://local/back/user/git";
            igual(G::targetForScheduleMachine(t0, true, false, "fc16"),
                  std::string("zfsm://fc16/back/user/git"),
                  "schedule target: the client's local, on another machine, by its name");
            igual(G::targetForScheduleMachine(t0, true, true, "fc16"), t0,
                  "schedule target: on the client's own machine it stays local");
            igual(G::targetForScheduleMachine("zfsm://unib/ppal/x", false, false, "fc16"),
                  std::string("zfsm://unib/ppal/x"), "schedule target: another machine, as is");
            igual(G::targetForScheduleMachine(t0, true, false, ""), t0,
                  "schedule target: no name for the client, as is");
            std::string c, d;
            comprobar(G::splitTarget(G::targetForScheduleMachine(t0, true, false, "fc16"), c, d)
                          && c == "fc16" && d == "back/user/git",
                      "schedule target: still a valid target");
        }

        // Sin material TLS no hay nada que entregar, y el motivo se distingue de «no hay otras».
        const std::vector<zfsmgr::base::ConnectionProfile> sinTls = {perfil("local", true),
                                                                    perfil("unibody", false)};
        igual(PE::labelOf(PE::composeHandover(sinTls, "local", "", "fc16").failure),
              PE::labelOf(PE::Failure::NoTlsMaterial), "peers: las hay pero sin certificados");
        igual(
            PE::labelOf(PE::composeHandover({perfil("local", true)}, "local", "", "fc16").failure),
            PE::labelOf(PE::Failure::NoOtherConnections), "peers: no hay ninguna otra");
    }

    {
        // Las cuatro acciones que mueven contenido: Desglosar, Ensamblar, Hacia Dir.
        namespace AV = zfsmgr::commands::advanced;

        // **La regla que costó descubrir ejecutando.** El agente comprueba cada hijo con
        // `zfs list <hijo>`: un nombre relativo no existe para él, y la operación se saldaba
        // con «ya absorbido» y rc=0 —decía que sí sin hacer nada—.
        igual(AV::childWithFullName("tank/datos", "fotos"), "tank/datos/fotos",
              "avanzadas: un relativo se completa");
        igual(AV::childWithFullName("tank/datos", "tank/datos/fotos"), "tank/datos/fotos",
              "avanzadas: uno completo se respeta");
        // Un nieto ya lleva barra: completarlo otra vez daría «tank/datos/tank/datos/…».
        igual(AV::childWithFullName("tank/datos", "tank/datos/fotos/2024"),
              "tank/datos/fotos/2024", "avanzadas: un nieto no se vuelve a completar");
        igual(AV::childWithFullName("tank/datos", "  fotos  "), "tank/datos/fotos",
              "avanzadas: se recortan los espacios");
        igual(AV::childWithFullName("tank/datos", ""), "", "avanzadas: vacío sigue vacío");

        {
            const auto a1 = AV::argvAssemble("tank/datos", {"fotos", "tank/datos/musica"});
            comprobar(a1 == std::vector<std::string>{"--mutate-advanced-assemble", "tank/datos",
                                                     "tank/datos/fotos", "tank/datos/musica"},
                      "avanzadas: ensamblar completa unos y respeta otros");
            comprobar(AV::argvAssemble("tank/datos", {}).empty(),
                      "avanzadas: ensamblar sin hijos no manda nada");
            comprobar(AV::argvAssemble("tank/datos", {"", "  "}).empty(),
                      "avanzadas: hijos vacíos tampoco cuentan");
            comprobar(AV::argvAssemble("", {"fotos"}).empty(),
                      "avanzadas: sin dataset no hay orden");
        }

        {
            const auto d = AV::argvBreakdown("tank/datos", {{"fotos", "fotos"}, {"cine", "cine"}});
            comprobar(d == std::vector<std::string>{"--mutate-advanced-breakdown", "tank/datos",
                                                    "fotos", "fotos", "cine", "cine"},
                      "avanzadas: desglosar empareja subdirectorio y dataset");
            // Un par a medias desplazaría TODOS los siguientes: el verbo los lee de dos en
            // dos y el daemon acabaría creando un dataset con el nombre de un directorio.
            const auto medio = AV::argvBreakdown("tank/datos", {{"fotos", ""}, {"cine", "cine"}});
            comprobar(medio == std::vector<std::string>{"--mutate-advanced-breakdown", "tank/datos",
                                                        "cine", "cine"},
                      "avanzadas: un par a medias se descarta entero, no a medias");
            comprobar(AV::argvBreakdown("tank/datos", {}).empty(),
                      "avanzadas: desglosar sin pares no manda nada");
            comprobar(AV::argvBreakdown("tank/datos", {{"fotos", ""}}).empty(),
                      "avanzadas: si el único par está a medias, tampoco");
        }

        {
            comprobar(AV::isValidDestinationPath("/mnt/copia"), "avanzadas: ruta absoluta Unix");
            comprobar(AV::isValidDestinationPath("Z:/copia"), "avanzadas: ruta con unidad Windows");
            comprobar(!AV::isValidDestinationPath("copia"),
                      "avanzadas: una relativa NO, el daemon la abriría desde su propio sitio");
            comprobar(!AV::isValidDestinationPath(""), "avanzadas: vacía tampoco");

            const auto t = AV::argvToDir("tank/datos", "/mnt/copia", false);
            comprobar(t == std::vector<std::string>{"--mutate-advanced-todir", "tank/datos",
                                                    "/mnt/copia", "0"},
                      "avanzadas: hacia dir sin destruir el origen");
            const auto t2 = AV::argvToDir("tank/datos", "/mnt/copia", true);
            igual(t2.back(), "1", "avanzadas: y con destrucción del origen es «1»");
            comprobar(AV::argvToDir("tank/datos", "relativa", false).empty(),
                      "avanzadas: con una ruta que no sirve no se manda nada");
        }

        {
            // Desde Dir: dónde cae cada origen dentro del dataset.
            using O = AV::FromDirSource;

            // Uno solo: el dataset ES el directorio, así que su contenido va a la raíz.
            const auto uno = AV::destinationSubdirs({O{"/home/ana/docs", "fc16", false}});
            comprobar(uno == std::vector<std::string>{""},
                      "desdedir: un solo origen va a la raíz del dataset");

            // Varios con nombres distintos: cada uno al suyo.
            const auto varios = AV::destinationSubdirs(
                {O{"/home/ana/docs", "fc16", false}, O{"/home/ana/fotos", "fc16", false}});
            comprobar(varios == std::vector<std::string>{"docs", "fotos"},
                      "desdedir: varios orígenes, cada uno a su subdirectorio");

            // Mismo nombre en máquinas distintas: desempata la máquina.
            const auto dosMaquinas = AV::destinationSubdirs(
                {O{"/home/ana/docs", "fc16", false}, O{"/home/ana/docs", "unibody", false}});
            comprobar(dosMaquinas == std::vector<std::string>{"fc16-docs", "unibody-docs"},
                      "desdedir: el mismo nombre en dos máquinas se separa por máquina");

            // **El fallo que esto arregla.** Dos directorios con el mismo nombre en la MISMA
            // máquina daban los dos «fc16-docs»: el segundo tar se extraía encima del
            // primero y se perdía contenido sin decir nada.
            const auto mismaMaquina = AV::destinationSubdirs(
                {O{"/a/docs", "fc16", false}, O{"/b/docs", "fc16", false}});
            comprobar(mismaMaquina.size() == 2 && mismaMaquina[0] != mismaMaquina[1],
                      "desdedir: dos con el mismo nombre en la misma máquina NO se pisan");
            comprobar(mismaMaquina == std::vector<std::string>{"fc16-docs", "fc16-docs-2"},
                      "desdedir: el segundo lleva sufijo");

            // Windows: los separadores son «\\».
            const auto win = AV::destinationSubdirs(
                {O{"C:\\Users\\ana\\docs", "oldlau", true}, O{"/home/ana/fotos", "fc16", false}});
            comprobar(win == std::vector<std::string>{"docs", "fotos"},
                      "desdedir: una ruta de Windows también deja su último tramo");

            // Barras finales: «/home/ana/docs/» es el mismo directorio.
            const auto conBarra = AV::destinationSubdirs(
                {O{"/home/ana/docs///", "fc16", false}, O{"/home/ana/fotos", "fc16", false}});
            igual(conBarra[0], "docs", "desdedir: las barras finales no cuentan");

            // Una raíz no deja nombre detrás. Sin esto ese origen se iría a la raíz del
            // dataset mientras los demás van a su subdirectorio.
            const auto raiz = AV::destinationSubdirs(
                {O{"/", "fc16", false}, O{"/home/ana/fotos", "fc16", false}});
            comprobar(!raiz[0].empty() && raiz[0] != raiz[1],
                      "desdedir: una ruta sin último tramo tampoco se va a la raíz");

            // Un nombre de conexión con una barra dentro habría creado un nivel de más.
            const auto sucio = AV::destinationSubdirs(
                {O{"/a/docs", "casa/fc16", false}, O{"/b/docs", "casa/fc16", false}});
            comprobar(sucio[0].find('/') == std::string::npos,
                      "desdedir: el nombre resultante no lleva separadores");

            // Y «..» no puede salir del dataset.
            const auto fuera = AV::destinationSubdirs(
                {O{"/home/ana/..", "fc16", false}, O{"/home/ana/fotos", "fc16", false}});
            comprobar(fuera[0].find("..") == std::string::npos
                          || AV::isValidRelativeSubdir(fuera[0]),
                      "desdedir: no se compone un destino que salga del dataset");
        }

        {
            // Subárboles de ficheros: `+content/{a,b}`.
            comprobar(AV::contentPaths("") == std::vector<std::string>{""},
                      "contenido: sin ruta es el árbol entero");
            comprobar(AV::contentPaths("sub") == std::vector<std::string>{"sub"},
                      "contenido: una ruta suelta");
            comprobar(AV::contentPaths("{a,b,dir}")
                          == std::vector<std::string>{"a", "b", "dir"},
                      "contenido: las llaves se expanden");
            comprobar(AV::contentPaths("docs/{2024,2025}")
                          == std::vector<std::string>{"docs/2024", "docs/2025"},
                      "contenido: con prefijo delante");
            comprobar(AV::contentPaths(" {a , b } ")
                          == std::vector<std::string>{"a", "b"},
                      "contenido: se recortan los espacios de cada pieza");
            // Lo mal escrito NO se adivina: devolver algo a medias sincronizaría una parte
            // distinta de la que se pidió, y con `--delete` eso borra.
            comprobar(AV::contentPaths("{a,b").empty(), "contenido: sin cerrar, nada");
            comprobar(AV::contentPaths("a,b}").empty(), "contenido: cierre suelto, nada");
            comprobar(AV::contentPaths("{a,{b,c}}").empty(), "contenido: anidadas, nada");
            comprobar(AV::contentPaths("{a,,b}").empty(), "contenido: pieza vacía, nada");
            comprobar(AV::contentPaths("{}").empty(), "contenido: llaves vacías, nada");
            comprobar(AV::contentPaths("{a,b}/{c,d}").empty(),
                      "contenido: dos grupos, nada");

            // Y lo que no puede salir del árbol. Quien lo ejecuta corre como root, y el
            // daemon NO lo comprueba para rsync: solo exige que la ruta sea absoluta.
            comprobar(AV::isValidContentPath(""), "contenido: la raíz vale");
            comprobar(AV::isValidContentPath("a/b"), "contenido: una relativa vale");
            comprobar(!AV::isValidContentPath("/etc"), "contenido: absoluta no");
            comprobar(!AV::isValidContentPath("../fuera"), "contenido: «..» no");
            comprobar(!AV::isValidContentPath("sub/../../etc"),
                      "contenido: «..» en medio tampoco");
        }

        {
            // El subdirectorio, comprobado ANTES de abrir la tubería y no después, como
            // hacía el daemon: para cuando él lo miraba, el tar ya estaba corriendo.
            comprobar(AV::isValidRelativeSubdir(""),
                      "desdedir: vacío vale, es la raíz del dataset");
            comprobar(AV::isValidRelativeSubdir("copia/2026"),
                      "desdedir: un relativo con niveles vale");
            comprobar(!AV::isValidRelativeSubdir("/copia"),
                      "desdedir: absoluto no es «dentro del dataset»");
            comprobar(!AV::isValidRelativeSubdir("../fuera"),
                      "desdedir: «..» saldría del punto de montaje");
            comprobar(!AV::isValidRelativeSubdir("con\ttabulador"),
                      "desdedir: un tabulador rompe el registro y la vista previa");

            const auto fd = AV::argvFromDir("tank/datos", "copia");
            comprobar(fd == std::vector<std::string>{"--mutate-advanced-fromdir", "tank/datos",
                                                     "copia"},
                      "desdedir: el argv lleva dataset y subdirectorio");
            // Sin subdirectorio NO se manda una cadena vacía detrás: el verbo lo trata como
            // opcional y una vacía le pide que decida qué significa.
            const auto fdRaiz = AV::argvFromDir("tank/datos", "");
            comprobar(fdRaiz == std::vector<std::string>{"--mutate-advanced-fromdir", "tank/datos"},
                      "desdedir: a la raíz se manda solo el dataset");
            comprobar(AV::argvFromDir("tank/datos", "../fuera").empty(),
                      "desdedir: con un subdirectorio que no vale no se manda nada");
            comprobar(AV::argvFromDir("", "copia").empty(),
                      "desdedir: sin dataset tampoco");

            // La primera mitad, la que permite hacerlo sin tubería de shell.
            const auto prep = AV::argvFromDirPrepare("tank/datos", "copia/2026");
            comprobar(prep == std::vector<std::string>{"--mutate-advanced-fromdir-prepare",
                                                       "tank/datos", "copia/2026"},
                      "desdedir: el argv de preparar el destino");
            comprobar(AV::argvFromDirPrepare("tank/datos", "../fuera").empty(),
                      "desdedir: preparar tampoco acepta salir del dataset");

            igual(AV::preparedPath("DST=/tpool/datos/copia/2026\n"), "/tpool/datos/copia/2026",
                  "desdedir: se lee la ruta preparada");
            // Por SSH la respuesta puede venir con un aviso delante: quedarse con la primera
            // línea daría una ruta que no es.
            igual(AV::preparedPath("Warning: algo\nDST=/tpool/x\n"), "/tpool/x",
                  "desdedir: la ruta se busca por su línea, no al principio");
            comprobar(AV::preparedPath("PORT=1234\n").empty(),
                      "desdedir: sin línea DST no hay ruta");

            // Las dos puntas con daemon, no una. Al camino del tar le basta con el destino.
            comprobar(AV::canUseTreeTransfer(true, true), "desdedir: con daemon en las dos, árbol");
            comprobar(!AV::canUseTreeTransfer(false, true),
                      "desdedir: sin daemon en el origen, no hay quien envíe");
            comprobar(!AV::canUseTreeTransfer(true, false),
                      "desdedir: sin daemon en el destino, no hay quien escuche");
        }
    }

    {
        // Lo que se le PIDE al agente: una función por cosa, para que el nombre del verbo no
        // se escriba en tres clientes distintos.
        namespace PE2 = zfsmgr::commands::requests;

        comprobar(PE2::poolList() == std::vector<std::string>{"--dump-zpool-list"},
                  "peticiones: la lista de pools no lleva argumentos");
        comprobar(PE2::poolStatus("tank")
                      == std::vector<std::string>{"--dump-zpool-status", "tank"},
                  "peticiones: el estado de un pool");

        // **Un verbo pelado NO se manda.** El daemon contestaría con su línea de uso y rc=2,
        // que es un error mucho peor de leer que no haber preguntado.
        comprobar(PE2::poolStatus("").empty(), "peticiones: sin pool no se pregunta");
        comprobar(PE2::poolStatus("   ").empty(), "peticiones: y los espacios no cuentan");

        // El orden es propiedad y luego objeto, que es al revés de como se dice en voz alta.
        comprobar(PE2::datasetProperty("mountpoint", "tank/datos")
                      == std::vector<std::string>{"--dump-zfs-get-prop", "mountpoint",
                                                  "tank/datos"},
                  "peticiones: una propiedad va antes que su objeto");
        comprobar(PE2::datasetProperty("", "tank/datos").empty(),
                  "peticiones: sin propiedad tampoco");

        // Los holds aceptan varios objetos detrás.
        comprobar(PE2::holdsOf({"tank@a", "tank@b"})
                      == std::vector<std::string>{"--dump-zfs-holds", "tank@a", "tank@b"},
                  "peticiones: varios objetos en una sola llamada");
        comprobar(PE2::holdsOf({}).empty(), "peticiones: sin objetos no hay holds que leer");
        comprobar(PE2::holdsOf({"", "  "}).empty(),
                  "peticiones: y unos objetos vacíos no son objetos");

        // El registro sin número pide desde el principio, y **no** manda una cadena vacía
        // detrás: no es lo mismo que no mandar nada.
        // Son BYTES, no líneas: el daemon hace `seek`. Cero y cero es el fichero entero, y
        // entonces no se mandan los argumentos.
        comprobar(PE2::daemonLog(0, 0) == std::vector<std::string>{"--dump-daemon-log"},
                  "peticiones: el registro entero no lleva argumentos");
        comprobar(PE2::daemonLog(0, 4096)
                      == std::vector<std::string>{"--dump-daemon-log", "0", "4096"},
                  "peticiones: con tope de bytes van los dos");

        {
            // Encolar pone el verbo DELANTE, no detrás.
            const auto e = PE2::enqueue({"--mutate-advanced-todir", "tank/d", "/mnt/x", "0"});
            comprobar(e == std::vector<std::string>{"--job-submit", "--mutate-advanced-todir",
                                                    "tank/d", "/mnt/x", "0"},
                      "peticiones: --job-submit va delante de lo que encola");
            // Y lo que el daemon no sabe encolar no se manda: rebotaría.
            comprobar(PE2::enqueue({"--mutate-zfs-destroy", "tank@a"}).empty(),
                      "peticiones: un verbo no encolable no se encola");
            comprobar(PE2::enqueue({}).empty(), "peticiones: nada que encolar, nada que mandar");
            comprobar(PE2::canEnqueue("--tree-send-to-peer"),
                      "peticiones: el árbol entre daemons sí se encola");
            comprobar(!PE2::canEnqueue("--dump-zpool-list"),
                      "peticiones: una lectura no es un trabajo");
        }
    }

    {
        // Mantenimiento de pools.
        namespace PL = zfsmgr::commands::pools;
        using Op = PL::Operation;
        using Phase = PL::Phase;

        // **La regla que más cuesta ver**: «parar» y «pausar» NO son la misma letra.
        // `-s` significa PARAR en scrub y SUSPENDER en initialize. Un cliente que use la
        // misma para las tres pone un botón que dice una cosa y hace otra; pasó.
        comprobar(PL::argv(Op::Scrub, "tank", Phase::Stop)
                      == std::vector<std::string>{"scrub", "-s", "tank"},
                  "pools: parar un scrub es -s");
        comprobar(PL::argv(Op::Scrub, "tank", Phase::Pause)
                      == std::vector<std::string>{"scrub", "-p", "tank"},
                  "pools: pausar un scrub es -p");
        comprobar(PL::argv(Op::Initialize, "tank", Phase::Stop)
                      == std::vector<std::string>{"initialize", "-c", "tank"},
                  "pools: parar un initialize es -c, NO -s");
        comprobar(PL::argv(Op::Initialize, "tank", Phase::Pause)
                      == std::vector<std::string>{"initialize", "-s", "tank"},
                  "pools: y suspenderlo sí es -s");
        comprobar(PL::argv(Op::Trim, "tank", Phase::Stop)
                      == std::vector<std::string>{"trim", "-c", "tank"},
                  "pools: trim se comporta como initialize, no como scrub");

        // El orden: banderas, pool, discos. Las dos mitades vienen de verlo fallar.
        comprobar(PL::argv(Op::Trim, "tank", Phase::Start, {"-r", "100M"}, {"sda", "sdb"})
                      == std::vector<std::string>{"trim", "-r", "100M", "tank", "sda", "sdb"},
                  "pools: banderas antes del pool y discos después");

        // Pedir una fase a algo que no la admite no se manda: `zpool export -s` es un error
        // de sintaxis, y vale más no mandarlo que traducir la queja de zpool.
        comprobar(PL::argv(Op::Export, "tank", Phase::Stop).empty(),
                  "pools: export no admite fase, así que no se manda nada");
        comprobar(PL::argv(Op::Scrub, "").empty(), "pools: sin pool no hay orden");

        // Qué se confirma, y por qué no es solo «lo que destruye».
        comprobar(PL::isIrreversible(Op::Destroy), "pools: destroy no se deshace");
        comprobar(PL::isIrreversible(Op::Upgrade), "pools: upgrade tampoco");
        comprobar(PL::isIrreversible(Op::Reguid), "pools: ni reguid");
        comprobar(!PL::isIrreversible(Op::Clear), "pools: clear sí se deshace… pero");
        comprobar(PL::needsConfirmation(Op::Clear),
                  "pools: …se pregunta igual: borra la cuenta de errores y se teclea sin querer");
        comprobar(PL::needsConfirmation(Op::Export),
                  "pools: y export, porque el pool desaparece de esa máquina");
        comprobar(!PL::needsConfirmation(Op::Scrub), "pools: un scrub no necesita permiso");

        comprobar(PL::isValidPoolName("tank2"), "pools: nombre válido");
        comprobar(!PL::isValidPoolName("9tank"), "pools: no puede empezar por dígito");
        comprobar(!PL::isValidPoolName("con/barra"), "pools: la barra haría un dataset");
        comprobar(!PL::isValidPoolName("con espacio"), "pools: ni espacios");
    }

    {
        // Instantáneas.
        namespace IN = zfsmgr::commands::snapshots;
        using Al = IN::Scope;

        comprobar(IN::isSnapshot("tank/d@ayer"), "inst: con arroba lo es");
        comprobar(!IN::isSnapshot("tank/d"), "inst: sin arroba no");
        igual(IN::snapshotName("tank/d", "ayer"), "tank/d@ayer", "inst: se compone");
        igual(IN::snapshotName("tank/d", "otro@ayer"), "otro@ayer",
              "inst: si ya trae arroba, se respeta");

        // El alcance, con nombres en vez de letras sueltas.
        igual(IN::scopeFlag(Al::Only), "", "inst: solo, sin letra");
        igual(IN::scopeFlag(Al::Descendants), "r", "inst: descendientes es r");
        igual(IN::scopeFlag(Al::Dependents), "R", "inst: dependientes es R");
        comprobar(!IN::reachesBeyondTarget(Al::Only), "inst: solo no arrastra");
        comprobar(IN::reachesBeyondTarget(Al::Dependents), "inst: dependientes sí");

        comprobar(IN::argvDestroy("tank/d@ayer", false)
                      == std::vector<std::string>{"--mutate-zfs-destroy", "tank/d@ayer", "0", ""},
                  "inst: destruir una instantánea");
        comprobar(IN::argvDestroy("tank/d", true, Al::Dependents)
                      == std::vector<std::string>{"--mutate-zfs-destroy", "tank/d", "1", "R"},
                  "inst: destruir un dataset con todo lo que dependa");
        comprobar(IN::argvDestroy("", false).empty(), "inst: sin objeto no hay orden");

        // Rollback exige instantánea: volver atrás a un dataset no significa nada.
        comprobar(IN::argvRollback("tank/d@ayer", false, Al::Descendants)
                      == std::vector<std::string>{"--mutate-zfs-rollback", "tank/d@ayer", "0", "r"},
                  "inst: rollback con descendientes");
        comprobar(IN::argvRollback("tank/d", false).empty(),
                  "inst: rollback sobre un dataset no se manda");

        comprobar(IN::argvClone("tank/d@ayer", "tank/copia")
                      == std::vector<std::string>{"--mutate-zfs-clone", "tank/d@ayer", "tank/copia"},
                  "inst: clonar");
        comprobar(IN::argvClone("tank/d", "tank/copia").empty(),
                  "inst: clonar exige que el origen sea instantánea");
        comprobar(IN::argvClone("tank/d@ayer", "tank/copia@x").empty(),
                  "inst: y que el destino NO lo sea");

        // El verbo tipado de hold NO admite -r; recursivo va por la forma genérica.
        comprobar(IN::argvZfsHold("micopia", "tank/d@ayer", true)
                      == std::vector<std::string>{"hold", "-r", "micopia", "tank/d@ayer"},
                  "inst: retener recursivo va por el verbo genérico de zfs");
        comprobar(IN::argvZfsHold("micopia", "tank/d@ayer", false)
                      == std::vector<std::string>{"hold", "micopia", "tank/d@ayer"},
                  "inst: y sin -r cuando no se pide");

        comprobar(!IN::isValidTag("con espacio"), "inst: la etiqueta no lleva espacios");
        comprobar(!IN::isValidTag("con@arroba"), "inst: ni arrobas");
        comprobar(!IN::isValidTag("con/barra"), "inst: ni barras");
        comprobar(!IN::isValidTag(""), "inst: ni vacía");
        comprobar(IN::isValidTag("mi-copia_2024.1"), "inst: guiones y puntos sí");
    }

    {
        // Datasets.
        namespace DS = zfsmgr::commands::datasets;

        // **La regla del renombrado**: un nombre SIN barra cambia la hoja y deja el dataset donde está. Sin ella, teclear
        // «fotos» manda `zfs rename tank/media/cine fotos` y ZFS responde «cannot create
        // 'fotos': missing dataset name», que no dice qué hay que hacer. Comprobado en vivo.
        igual(DS::renamedName("tank/media/cine", "fotos"), "tank/media/fotos",
              "ds: sin barra, se conserva el padre");
        igual(DS::renamedName("tank/media/cine", "tank/otro/fotos"), "tank/otro/fotos",
              "ds: con barra, se mueve donde diga");
        igual(DS::renamedName("tank", "otro"), "otro",
              "ds: un pool raíz no tiene padre que anteponer");

        comprobar(DS::argvRename("tank/d", "e")
                      == std::vector<std::string>{"rename", "tank/d", "tank/e"},
                  "ds: renombrar dentro del mismo padre");
        comprobar(DS::argvRename("tank/d", "d").empty(),
                  "ds: renombrar a lo mismo no es una orden");
        comprobar(DS::argvRename("tank/d", "con@arroba").empty(),
                  "ds: la arroba haría una instantánea");

        comprobar(DS::isValidName("tank/d_1-2.3:x"), "ds: nombre corriente");
        comprobar(!DS::isValidName("tank/"), "ds: no puede acabar en barra");
        comprobar(!DS::isValidName("/tank"), "ds: ni empezar");
        comprobar(!DS::isValidName("tank//d"), "ds: ni llevar barra doble");
        comprobar(!DS::isValidName("con espacio"), "ds: ni espacios");

        igual(DS::childName("tank/d", "sub"), "tank/d/sub", "ds: hijo");
        igual(DS::childName("tank/d", "otro/sub"), "otro/sub", "ds: con barra se respeta");

        comprobar(DS::argvSetProperty("tank/d", "atime", "off")
                      == std::vector<std::string>{"set", "atime=off", "tank/d"},
                  "ds: poner una propiedad");
        // Un valor vacío es legítimo; una propiedad con «=» dentro no.
        comprobar(DS::argvSetProperty("tank/d", "org.x:nota", "")
                      == std::vector<std::string>{"set", "org.x:nota=", "tank/d"},
                  "ds: el valor sí puede ir vacío");
        comprobar(DS::argvSetProperty("tank/d", "a=b", "c").empty(),
                  "ds: la propiedad no puede llevar «=» dentro");
        comprobar(DS::argvInheritProperty("tank/d", "atime")
                      == std::vector<std::string>{"inherit", "atime", "tank/d"},
                  "ds: heredar");
    }

    {
        // El guion de instalación de macOS: las tres condiciones que faltaban el día que
        // una instalación dijo «daemon instalado» y dejó la máquina sin daemon.
        //
        // No se comprueba «que instale» —eso pide un Mac—, sino que el TEXTO conserve los
        // tres eslabones. Cada uno se rompió por su cuenta y ninguno lo notaba nadie: la
        // instalación seguía saliendo en verde.
        namespace DI = zfsmgr::base::daemoninstall;
        const std::string mac = DI::installScript("macos", "1.2.3", "3");
        comprobar(mac.find("launchctl bootstrap system") != std::string::npos,
                  "macos: el guion arranca el servicio");
        comprobar(mac.find("bootstrap system /Library/LaunchDaemons/org.zfsmgr.agent.plist "
                           ">/dev/null 2>&1 || true")
                      == std::string::npos,
                  "macos: el fallo de «bootstrap» NO se silencia con «|| true»");
        comprobar(mac.find("pid = ") != std::string::npos && mac.find("[ -z \"$pid\" ]") != std::string::npos,
                  "macos: se exige un PID, no solo que el trabajo esté declarado");
        // Entre sacar el viejo y meter el nuevo tiene que haber una espera: `bootout` no es
        // inmediato y `bootstrap` lanzado encima falla.
        const std::size_t bo = mac.find("launchctl bootout");
        const std::size_t bs = mac.find("launchctl bootstrap");
        comprobar(bo != std::string::npos && bs != std::string::npos && bo < bs,
                  "macos: primero sacar, luego meter");
        comprobar(mac.find("|| break", bo) < bs,
                  "macos: se espera a que el trabajo viejo salga del dominio");

        // Una plataforma que no se reconoce cae al guion de systemd A PROPÓSITO —y ese
        // comprueba `systemctl` antes de nada—, así que NO se espera vacío.
        comprobar(DI::installScript("plan9", "1.2.3", "3").find("systemctl")
                      != std::string::npos,
                  "una plataforma desconocida cae al guion de systemd, que se planta solo");
    }
}

void caso50() {
    // --- parseHumanSize: el inverso de humanSize, sobre lo que escriben zpool y zfs
    {
        unsigned long long v = 0;
        comprobar(parseHumanSize("512B", v) && v == 512, "parseHumanSize lee 512B");
        comprobar(parseHumanSize("512", v) && v == 512, "parseHumanSize lee un numero pelado");
        comprobar(parseHumanSize("1K", v) && v == 1024, "parseHumanSize usa 1024 y no 1000");
        comprobar(parseHumanSize("67.5K", v) && v == 69120, "parseHumanSize admite decimales");
        comprobar(parseHumanSize("292M", v) && v == 306184192ULL, "parseHumanSize lee megas");
        comprobar(parseHumanSize("1.5G", v) && v == 1610612736ULL, "parseHumanSize lee gigas");
        comprobar(parseHumanSize("1.5GB", v) && v == 1610612736ULL,
                  "parseHumanSize admite el sufijo con B detras");
        // Ida y vuelta con humanSize: lo que una escribe, la otra lo lee.
        igual(humanSize(std::to_string(306184192ULL)), "292M",
              "humanSize y parseHumanSize hablan de lo mismo");
        // Lo que NO es un tamanyo tiene que decirse, no caer a cero: cero es legitimo.
        v = 12345;
        comprobar(!parseHumanSize("", v), "parseHumanSize rechaza el vacio");
        comprobar(!parseHumanSize("hola", v), "parseHumanSize rechaza lo que no es numero");
        comprobar(!parseHumanSize("10Z", v), "parseHumanSize rechaza una unidad inventada");
        comprobar(v == 12345, "parseHumanSize no toca la salida cuando falla");
        comprobar(parseHumanSize("0", v) && v == 0, "parseHumanSize lee el cero legitimo");
    }
}

void caso51() {
    // --- parseDedupDdt: el coste de la deduplicacion, de `zpool status -D`
    {
        // Medido en fc16 el 2026-10-09.
        const std::string real =
            "  pool: back\n state: ONLINE\n\nerrors: No known data errors\n\n"
            " dedup: DDT entries 1263256, size 430M on disk, 292M in core\n\n"
            "bucket              allocated                       referenced\n";
        const helpers::DedupDdt d = helpers::parseDedupDdt(real);
        comprobar(d.hayTabla, "parseDedupDdt encuentra la tabla");
        comprobar(d.entradas == 1263256ULL, "parseDedupDdt lee las entradas");
        comprobar(d.bytesEnDisco == 450887680ULL, "parseDedupDdt lee lo que ocupa en disco");
        comprobar(d.bytesEnMemoria == 306184192ULL, "parseDedupDdt lee lo que ocupa en RAM");

        // Un pool sin deduplicacion: es una RESPUESTA, no un fallo, y no son cero bytes
        // de una tabla que existe sino que no hay tabla.
        const helpers::DedupDdt sin = helpers::parseDedupDdt(
            "  pool: otro\n\nerrors: No known data errors\n\n dedup: no DDT entries\n");
        comprobar(!sin.hayTabla, "parseDedupDdt distingue que NO hay tabla");
        comprobar(sin.entradas == 0 && sin.bytesEnMemoria == 0,
                  "parseDedupDdt deja las cifras a cero cuando no hay tabla");

        // Nada que ver: tampoco inventa.
        comprobar(!helpers::parseDedupDdt("").hayTabla, "parseDedupDdt con entrada vacia no afirma nada");
        comprobar(!helpers::parseDedupDdt("  pool: x\n state: ONLINE\n").hayTabla,
                  "parseDedupDdt sin la linea de dedup no afirma nada");
        // Una linea mutilada NO puede pasar por una tabla de cero bytes.
        comprobar(!helpers::parseDedupDdt(" dedup: DDT entries 10, size on disk, in core\n").hayTabla,
                  "parseDedupDdt rechaza la linea incompleta");
    }
}

void caso52() {
    // --- El servicio de FreeBSD suelta los descriptores de quien lo arranca.
    //
    // Sin `-f`, `daemon(8)` y el agente heredaban la salida del guion de instalación; si esa
    // salida se estaba capturando, la captura no llegaba a EOF y la instalación no acababa
    // nunca aunque el daemon ya estuviera corriendo. Pasó en la primera instalación real en
    // FreeBSD, la 15.1.
    {
        const std::string rc = daemonpayload::freeBsdRcScript();
        comprobar(rc.find("command_args=\"-f ") != std::string::npos,
                  "rc.d de FreeBSD: daemon(8) con -f, que no hereda la salida del instalador");
        comprobar(rc.find("/usr/sbin/daemon") != std::string::npos,
                  "rc.d de FreeBSD: el agente va supervisado por daemon(8)");
    }
}

void caso53() {
    // --- sshHostKeyChanged: el aviso de clave cambiada, reconocido y localizado.
    {
        // El mensaje real que vio el usuario al apuntar una conexión a una IP que antes era
        // de otra máquina, tal cual lo escribe OpenSSH.
        const std::string real =
            "@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@\n"
            "@    WARNING: REMOTE HOST IDENTIFICATION HAS CHANGED!     @\n"
            "@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@@\n"
            "IT IS POSSIBLE THAT SOMEONE IS DOING SOMETHING NASTY!\n"
            "Offending ECDSA key in /home/Linarese/.ssh/known_hosts:92\n"
            "  remove with:\n"
            "  ssh-keygen -f '/home/Linarese/.ssh/known_hosts' -R '192.168.122.229'\n"
            "Host key for 192.168.122.229 has changed and you have requested strict checking.\n"
            "Host key verification failed.\n";
        std::string donde;
        comprobar(helpers::sshHostKeyChanged(real, donde), "sshHostKeyChanged reconoce el aviso");
        igual(donde, "/home/Linarese/.ssh/known_hosts:92",
              "sshHostKeyChanged saca el fichero y la línea, con sus mayúsculas");
        // Aplanado a una línea —como llega después de `oneLine`— también se reconoce.
        std::string plano = real;
        replaceAll(plano, "\n", " ");
        comprobar(helpers::sshHostKeyChanged(plano, donde) && donde == "/home/Linarese/.ssh/known_hosts:92",
                  "sshHostKeyChanged funciona con el texto en una sola línea");
        // Solo la frase final, sin cartel ni línea «Offending»: se reconoce, sin ubicación.
        comprobar(helpers::sshHostKeyChanged(
                      "Host key for unib has changed and you have requested strict checking.", donde)
                      && donde.empty(),
                  "sshHostKeyChanged sin la línea Offending deja la ubicación vacía");
        // Otros fallos de ssh NO son este.
        comprobar(!helpers::sshHostKeyChanged("ssh: connect to host mbp port 22: Connection timed out", donde),
                  "sshHostKeyChanged no confunde un tiempo agotado");
        comprobar(!helpers::sshHostKeyChanged("linarese@oldlau: Permission denied (publickey).", donde),
                  "sshHostKeyChanged no confunde una autenticación fallida");
        comprobar(!helpers::sshHostKeyChanged("", donde), "sshHostKeyChanged con vacío no afirma nada");
    }
}

void caso54() {
#ifndef _WIN32
    // --- SIGPIPE: el proceso sobrevive; sus hijos, no.
    {
        ignoreSigpipeExceptInChildren();
        ignoreSigpipeExceptInChildren();  // idempotente: dos llamadas, un solo atfork
        int tubo[2];
        comprobar(pipe(tubo) == 0, "SIGPIPE: se crea la tubería de prueba");
        close(tubo[0]);  // nadie leerá
        // En ESTE proceso, escribir sin lector devuelve EPIPE en vez de matarlo.
        errno = 0;
        const ssize_t n = write(tubo[1], "x", 1);
        comprobar(n == -1 && errno == EPIPE,
                  "SIGPIPE: escribir sin lector da EPIPE y el proceso sigue vivo");
        // En un HIJO, en cambio, vuelve el comportamiento por defecto: muere por SIGPIPE,
        // que es con lo que cuentan `zfs send` en una tubería o `ssh`.
        const pid_t hijo = fork();
        if (hijo == 0) {
            const ssize_t r = write(tubo[1], "x", 1);
            _exit(r == -1 ? 3 : 4);  // si llega aquí, NO murió por la señal
        }
        int estado = 0;
        waitpid(hijo, &estado, 0);
        comprobar(WIFSIGNALED(estado) && WTERMSIG(estado) == SIGPIPE,
                  "SIGPIPE: un hijo muere por la señal, como si nada hubiera cambiado");
        close(tubo[1]);
    }
#endif
}

void caso55() {
    // --- Patrones de las URL: llaves, comodines y escape.
    {
        const auto llaves = [](const std::string& pat) {
            std::vector<std::string> v;
            if (!expandBraces(pat, v)) {
                return std::string("<MAL>");
            }
            return join(v, "|");
        };
        igual(llaves("abc"), "abc", "llaves: sin llaves queda igual");
        igual(llaves("{a*,b*}"), "a*|b*", "llaves: el ejemplo de las propiedades");
        igual(llaves("{a*, b*}"), "a*|b*", "llaves: con espacio tras la coma, como se escribe");
        igual(llaves("x{a,b}y"), "xay|xby", "llaves: con texto antes y después");
        igual(llaves("{a,b}{1,2}"), "a1|a2|b1|b2", "llaves: dos grupos se combinan");
        igual(llaves("{a,{b,c}}"), "a|b|c", "llaves: anidadas");
        igual(llaves("{a,a}"), "a", "llaves: sin repetidos");
        igual(llaves("{a,}"), "a|", "llaves: una alternativa vacía vale");
        igual(llaves("{a,b"), "<MAL>", "llaves: sin cerrar es un error");
        igual(llaves("a}b"), "<MAL>", "llaves: cerrar sin abrir es un error");
        igual(llaves("\\{a,b\\}"), "\\{a,b\\}", "llaves: escapadas no agrupan");

        comprobar(globMatch("u*", "used") && globMatch("u*", "u"), "glob: u* casa used y u");
        comprobar(!globMatch("u*", "available"), "glob: u* no casa available");
        comprobar(globMatch("*", ""), "glob: * casa el vacío");
        comprobar(globMatch("a?c", "abc") && !globMatch("a?c", "ac"), "glob: ? es exactamente uno");
        comprobar(globMatch("*.log", "x.y.log") && !globMatch("*.log", "x.log.gz"),
                  "glob: * retrocede hasta donde haga falta");
        comprobar(globMatch("auto-2024-*", "auto-2024-10-09_00.00"),
                  "glob: las instantáneas de un año");
        comprobar(globMatch("[abc]x", "bx") && !globMatch("[abc]x", "dx"), "glob: clase");
        comprobar(globMatch("[a-c]x", "bx") && !globMatch("[a-c]x", "dx"), "glob: rango");
        comprobar(globMatch("[!a]x", "bx") && !globMatch("[!a]x", "ax"), "glob: clase negada");
        comprobar(globMatch("M*", "Media") && !globMatch("M*", "media"),
                  "glob: distingue mayúsculas, como ZFS");
        comprobar(globMatch("a\\*b", "a*b") && !globMatch("a\\*b", "axb"),
                  "glob: \\* es un asterisco literal");
        comprobar(globMatch("[x", "[x"), "glob: [ sin cerrar es literal");

        // En CRUDO, `%2A` es el asterisco escrito por quien NO quería un comodín.
        comprobar(hasWildcard("u*") && hasWildcard("{a,b}") && !hasWildcard("a%2Ab"),
                  "crudo: %2A no es comodín");
        comprobar(matchesRawPattern("a%2A*", "a*bc") && !matchesRawPattern("a%2A*", "abc"),
                  "crudo: %2A literal seguido de * comodín");
        comprobar(matchesRawPattern("{a*,%2C*}", ",x") && !matchesRawPattern("{a*,%2C*}", "b"),
                  "crudo: una coma escapada dentro de llaves es literal");
        comprobar(matchesRawPattern("{u*, a*}", "available") && matchesRawPattern("{u*, a*}", "used")
                      && !matchesRawPattern("{u*, a*}", "compression"),
                  "crudo: el ejemplo {a*,b*} completo");
        comprobar(matchesRawPattern("my%20data*", "my data 1"), "crudo: espacio codificado");
        comprobar(!checkRawPattern("{a,b") && !checkRawPattern("a%2") && checkRawPattern("a*"),
                  "crudo: detecta patrones mal formados");
    }
}

void caso56() {
    // --- compresión de los ficheros de `send`
    {
        namespace CZ = zfsmgr::compresion;
        CZ::Eleccion el;
        std::string err;
        comprobar(CZ::leeEleccion("zstd", el, err) && el.formato == CZ::Formato::Zstd && el.nivel == 3,
                  "comp: zstd sin nivel toma el 3");
        comprobar(CZ::leeEleccion("GZIP:9", el, err) && el.formato == CZ::Formato::Gzip && el.nivel == 9,
                  "comp: mayúsculas y nivel");
        comprobar(CZ::leeEleccion("lz4", el, err) && el.nivel == 0, "comp: lz4 por omisión es el rápido");
        comprobar(!CZ::leeEleccion("zstd:20", el, err) && !err.empty(), "comp: nivel de zstd fuera de rango");
        comprobar(!CZ::leeEleccion("gzip:0", el, err), "comp: gzip empieza en 1");
        comprobar(!CZ::leeEleccion("gzip:x", el, err) && !CZ::leeEleccion("gzip:", el, err),
                  "comp: un nivel que no es número");
        comprobar(!CZ::leeEleccion("bzip2", el, err), "comp: formato desconocido");
        comprobar(CZ::leeEleccion("none", el, err) && el.formato == CZ::Formato::Ninguno,
                  "comp: none es sin comprimir");
        comprobar(!CZ::leeEleccion("none:3", el, err), "comp: none no lleva nivel");
        CZ::Eleccion z9{CZ::Formato::Zstd, 9};
        igual(CZ::textoDe(z9), "zstd:9", "comp: texto canónico");

        // Un flujo de prueba que comprime algo pero no todo: repetitivo y con ruido.
        std::string original;
        unsigned int semilla = 12345;
        for (int i = 0; i < 3 * 1024 * 1024; ++i) {
            semilla = semilla * 1103515245u + 12345u;
            original.push_back(static_cast<char>((i % 4096 < 2048) ? 'A' + (i % 7) : (semilla >> 16)));
        }
        const unsigned char crudo[] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
        comprobar(CZ::detecta(crudo, sizeof(crudo)) == CZ::Formato::Ninguno,
                  "comp: un flujo crudo no se toma por comprimido");
        for (const char* nombre : {"gzip", "lz4", "zstd", "lz4:9"}) {
            CZ::Eleccion e;
            comprobar(CZ::leeEleccion(nombre, e, err), std::string("comp: elección ") + nombre);
            auto c = CZ::creaCompresor(e, err);
            comprobar(c != nullptr, std::string("comp: compresor ") + nombre);
            if (!c) {
                continue;
            }
            // En trozos irregulares, como llegan por el socket.
            std::string comprimido;
            std::size_t pos = 0;
            std::size_t trozo = 1;
            bool trozosBien = true;
            while (pos < original.size()) {
                const std::size_t n = std::min(trozo, original.size() - pos);
                trozosBien = c->comprime(original.data() + pos, n, comprimido, err) && trozosBien;
                pos += n;
                trozo = trozo * 3 + 7;
            }
            comprobar(trozosBien, std::string("comp: comprime en trozos ") + nombre);
            comprobar(c->termina(comprimido, err), std::string("comp: termina ") + nombre);
            comprobar(comprimido.size() < original.size(),
                      std::string("comp: ") + nombre + " reduce el tamaño");
            comprobar(CZ::detecta(reinterpret_cast<const unsigned char*>(comprimido.data()),
                                  comprimido.size()) == e.formato,
                      std::string("comp: se reconoce ") + nombre + " por sus primeros bytes");

            auto d = CZ::creaDescompresor(e.formato, err);
            std::string vuelta;
            pos = 0;
            trozo = 5;
            bool bien = d != nullptr;
            while (bien && pos < comprimido.size()) {
                const std::size_t n = std::min(trozo, comprimido.size() - pos);
                bien = d->descomprime(comprimido.data() + pos, n, vuelta, err);
                pos += n;
                trozo = trozo * 2 + 1;
            }
            comprobar(bien && vuelta == original, std::string("comp: ida y vuelta ") + nombre);
            comprobar(d && d->completo(), std::string("comp: ") + nombre + " entero se da por completo");

            // CORTADO: lo que distingue un fichero a medias de uno entero.
            auto d2 = CZ::creaDescompresor(e.formato, err);
            std::string media;
            const bool bien2 = d2->descomprime(comprimido.data(), comprimido.size() / 2, media, err);
            comprobar(bien2 && !d2->completo(),
                      std::string("comp: ") + nombre + " cortado NO se da por completo");

            // Dos frames seguidos, como `cat a b`: se aceptan.
            auto d3 = CZ::creaDescompresor(e.formato, err);
            std::string doble;
            const std::string dos = comprimido + comprimido;
            comprobar(d3->descomprime(dos.data(), dos.size(), doble, err) && d3->completo()
                          && doble == original + original,
                      std::string("comp: ") + nombre + " con dos frames seguidos");

            // Dañado: un byte cambiado en medio. Con la suma de comprobación, lz4 y zstd lo
            // ven; gzip también, por su CRC.
            std::string danado = comprimido;
            danado[danado.size() / 2] = static_cast<char>(danado[danado.size() / 2] ^ 0x5a);
            auto d4 = CZ::creaDescompresor(e.formato, err);
            std::string basura;
            err.clear();
            const bool ok4 = d4->descomprime(danado.data(), danado.size(), basura, err);
            comprobar(!ok4 || basura != original,
                      std::string("comp: ") + nombre + " dañado no pasa por bueno");
        }
    }
}

// The cases, in the order they always ran. `zfsmgr_base_test <text>` runs only those whose
// name contains <text>; with no argument, all of them.

// ONE configuration for the whole network (src/base/network.h, docs/diseno_red_unica.md):
// the document, its canonical form and HMAC, the verdict on one received, and building it from
// a client's configuration.
void caso61() {
    namespace NW = zfsmgr::base::network;
    namespace J = zfsmgr::base::json;
    using zfsmgr::base::SecretCipher;
    const std::string clave = "clave-de-datos-de-prueba";
    const auto cifra = [&clave](const std::string& t) {
        std::string out;
        std::string err;
        SecretCipher::encryptEncv1(t, clave, out, err);
        return out;
    };
    const std::string pw = cifra("rpq");
    const std::string cert = cifra("CERT");

    // --- From a client's configuration: as fc16's is on disk.
    J::Value config;
    {
        std::string err;
        const std::string texto =
            R"({"master":{"version":1,"slots":[{"type":"password","value":"x"}],"fido_salt":"s"},)"
            R"("master_check":"chk","connections":[)"
            R"({"id":"local","name":"Local","conn_type":"LOCAL","host":"localhost","port":0,)"
            R"("machine_uid":"u-fc16","username":"ana","use_sudo":true,"password":")"
            + pw
            + R"(",)"
              R"("os_type":"Linux","ssh_address_family":"auto","key_path":""},)"
              R"({"id":"unib","name":"unib","conn_type":"SSH","host":"unib","port":22,)"
              R"("machine_uid":"u-unib","username":"ana","use_sudo":true,"password":")"
            + pw
            + R"(",)"
              R"("os_type":"Linux","ssh_address_family":"auto","key_path":"/home/ana/.ssh/id_rsa"}]})";
        comprobar(J::parse(texto, config, &err), "red: la configuración de prueba se lee");
    }
    J::Value trust;
    {
        std::string err;
        J::parse(
            R"({"connections":[{"id":"unib","daemon_tls_port":47653,"daemon_tls_server_cert_pem":")"
                + cert + R"(","daemon_tls_client_cert_pem":")" + cert
                + R"(","daemon_tls_client_key_pem":")" + cert + R"("}]})",
            trust, &err);
    }
    NW::Document d;
    NW::LocalSettings local;
    std::string err;
    comprobar(NW::fromClientConfig(config, trust, "fc16", "u-fc16", 1000, d, local, err),
              "red: se construye desde la configuración de un cliente");
    comprobar(d.machines.size() == 2 && d.revision == 1 && d.writtenBy == "u-fc16",
              "red: dos máquinas, revisión 1, escrita por esta");
    comprobar(d.machines[0].name == "fc16"
                  && d.machines[0].addresses == std::vector<std::string>{"fc16"}
                  && d.machines[0].sshPort == 22,
              "red: la conexión Local pasa a ser la máquina con su nombre de red");
    comprobar(d.machines[1].tlsClientKey == cert && d.machines[1].password == pw,
              "red: los secretos pasan tal cual, cifrados");
    comprobar(local.keyPaths.count("u-unib") == 1 && local.keyPaths.count("u-fc16") == 0,
              "red: la ruta de la clave SSH se queda en el ordenador");
    comprobar(d.master["check"].toString() == "chk" && d.master["slots"].toArray().size() == 1,
              "red: el bloque maestro va con su comprobación");

    // Refused: a secret in the clear, a connection without uid, the same machine twice.
    {
        std::string t = J::toCompact(config);
        J::Value claro;
        J::parse(t.replace(t.find(pw), pw.size(), "en-claro"), claro, nullptr);
        NW::Document x;
        NW::LocalSettings y;
        comprobar(!NW::fromClientConfig(claro, trust, "fc16", "u-fc16", 1, x, y, err)
                      && err.find("clear") != std::string::npos,
                  "red: un secreto en claro no entra");
        std::string t2 = J::toCompact(config);
        J::Value sinUid;
        J::parse(t2.replace(t2.find("u-unib"), 6, ""), sinUid, nullptr);
        comprobar(!NW::fromClientConfig(sinUid, trust, "fc16", "u-fc16", 1, x, y, err),
                  "red: una conexión sin uid no entra");
        std::string t3 = J::toCompact(config);
        J::Value dos;
        J::parse(t3.replace(t3.find("u-unib"), 6, "u-fc16"), dos, nullptr);
        comprobar(!NW::fromClientConfig(dos, trust, "fc16", "u-fc16", 1, x, y, err),
                  "red: la misma máquina dos veces no entra");
    }

    // --- The canonical form: the same content gives the same bytes, whatever the key order.
    {
        J::Value a;
        J::Value b;
        J::parse(R"({"b":1,"a":{"y":2,"x":[{"q":1,"p":2}]}})", a, nullptr);
        J::parse(R"({"a":{"x":[{"p":2,"q":1}],"y":2},"b":1})", b, nullptr);
        comprobar(NW::canonical(a) == NW::canonical(b), "red: forma canónica sin orden de claves");
    }

    // --- Integrity: signed with the data key; anything changed, or another key, fails.
    NW::sign(d, clave);
    comprobar(NW::verify(d, clave), "red: firmado, verifica");
    {
        NW::Document x = d;
        x.machines[1].addresses = {"atacante"};
        comprobar(!NW::verify(x, clave), "red: una dirección cambiada no verifica");
        x = d;
        x.revision = 99;
        comprobar(!NW::verify(x, clave), "red: la revisión está cubierta por la firma");
        comprobar(!NW::verify(d, "otra-clave"), "red: con otra clave no verifica");
    }
    // Round trip through JSON: still verifies.
    {
        NW::Document x;
        comprobar(NW::fromJson(J::Value(NW::toJson(d)), x, err) && NW::verify(x, clave),
                  "red: ida y vuelta por JSON, sigue verificando");
        J::Value v = NW::toJson(d);
        v.set("schema", J::Value(2));
        comprobar(!NW::fromJson(v, x, err), "red: un esquema desconocido no se lee");
    }

    // --- The verdict on a document received, against the copy.
    comprobar(NW::judge(d, clave, 0, "") == NW::Verdict::Newer, "red: sin copia, se adopta");
    comprobar(NW::judge(d, clave, 1, d.mac) == NW::Verdict::Same, "red: la misma, igual");
    comprobar(NW::judge(d, clave, 2, "otra") == NW::Verdict::Older, "red: una vieja no se adopta");
    {
        NW::Document x = d;
        x.machines[0].sudo = false;
        NW::sign(x, clave);
        comprobar(NW::judge(x, clave, 1, d.mac) == NW::Verdict::Diverged,
                  "red: misma revisión y otro contenido: divergencia");
        x.machines[0].sudo = true;  // changed after signing
        comprobar(NW::judge(x, clave, 0, "") == NW::Verdict::BadMac,
                  "red: tocada después de firmar: se rechaza");
    }
    // --- What the daemons, which cannot verify, keep when a peer offers one.
    comprobar(NW::offeredWins(1, "a", 2, "a") && !NW::offeredWins(2, "a", 1, "z"),
              "red: entre daemons gana la revisión mayor");
    comprobar(NW::offeredWins(3, "b", 3, "c") && !NW::offeredWins(3, "c", 3, "b")
                  && !NW::offeredWins(3, "c", 3, "c"),
              "red: con la misma revisión gana siempre la misma, para que todos acaben igual");
    // --- What a client loads from it: the shapes of config.json and trust-store.json. THIS
    // computer's machine is the LOCAL one, called by its network name; the others go by SSH to
    // their address, or to this computer's preferred one.
    {
        NW::LocalSettings mio;
        mio.keyPaths["u-unib"] = "/home/ana/.ssh/id_rsa";
        mio.preferredAddress["u-unib"] = "100.99.1.2";
        J::Value cfg;
        J::Value tr;
        NW::toClientConfig(d, mio, "u-fc16", cfg, tr);
        const J::Array& cs = cfg["connections"].toArray();
        comprobar(cs.size() == 2 && cs[0]["id"].toString() == "fc16"
                      && cs[0]["conn_type"].toString() == "LOCAL",
                  "red: la máquina propia es la local, con su nombre de red");
        comprobar(cs[1]["conn_type"].toString() == "SSH" && cs[1]["host"].toString() == "100.99.1.2"
                      && cs[1]["key_path"].toString() == "/home/ana/.ssh/id_rsa",
                  "red: las demás, por SSH a la dirección preferida de este ordenador y su clave");
        comprobar(cfg["master_check"].toString() == "chk" && !cfg["master"].contains("check"),
                  "red: el bloque maestro vuelve como lo guarda config.json");
        comprobar(
            tr["connections"].toArray().size() == 1
                && tr["connections"].toArray()[0]["daemon_tls_client_key_pem"].toString() == cert,
            "red: el material TLS, al almacén de confianza");
        // And back: the same network.
        NW::Document vuelta;
        NW::LocalSettings l2;
        comprobar(NW::fromClientConfig(cfg, tr, "fc16", "u-fc16", 1000, vuelta, l2, err)
                      && vuelta.machines.size() == 2 && vuelta.machines[1].tlsClientKey == cert,
                  "red: ida y vuelta entre la red y la configuración de un cliente");
        // macOS gives its uid in capitals; the network keeps it as the daemon reported it.
        NW::toClientConfig(d, mio, "U-FC16", cfg, tr);
        comprobar(cfg["connections"].toArray()[0]["conn_type"].toString() == "LOCAL",
                  "red: la máquina propia se reconoce aunque su uid venga en mayúsculas");
        NW::toClientConfig(d, mio, "u-otro", cfg, tr);
        comprobar(cfg["connections"].toArray()[0]["conn_type"].toString() == "SSH",
                  "red: desde otro ordenador, fc16 es una máquina más");
    }

    // --- Publication (3b): what this client changed, merged on top of what the network has.
    {
        NW::LocalSettings mio;
        J::Value cfg;
        J::Value tr;
        NW::toClientConfig(d, mio, "u-fc16", cfg, tr);
        std::vector<std::string> sinUid;
        NW::Document igual = NW::fromMaterialized(d, cfg, tr, mio, sinUid);
        comprobar(NW::sameContent(igual, d) && sinUid.empty(),
                  "red: sin cambios en los ficheros, el mismo contenido");
        // This client edits unib's host and user; meanwhile someone else changed fc16's sudo.
        J::Value cfg2 = cfg;
        {
            std::string t = J::toCompact(cfg);
            const std::string viejo = R"("host":"unib")";
            t.replace(t.find(viejo), viejo.size(), R"("host":"unib.lan")");
            J::parse(t, cfg2, nullptr);
        }
        NW::Document mia = NW::fromMaterialized(d, cfg2, tr, mio, sinUid);
        comprobar(!NW::sameContent(mia, d)
                      && mia.machines[1].addresses == std::vector<std::string>{"unib.lan", "unib"},
                  "red: una dirección editada pasa a ser la primera, sin perder las otras");
        NW::Document suya = d;
        suya.revision = 5;
        suya.machines[0].sudo = false;
        NW::Document fusion = NW::threeWay(d, mia, suya);
        comprobar(
            fusion.machines[0].sudo == false && fusion.machines[1].addresses.front() == "unib.lan",
            "red: la fusión conserva lo de otro y aplica lo de este cliente");
        // Removed here, kept there if it was not touched here: dropped; added here: added.
        NW::Document sinUnib = d;
        sinUnib.machines.pop_back();
        comprobar(NW::threeWay(d, sinUnib, suya).machines.size() == 1,
                  "red: una máquina quitada aquí se quita");
        NW::Document conNueva = d;
        NW::Machine nueva;
        nueva.uid = "u-nueva";
        nueva.name = "nueva";
        conNueva.machines.push_back(nueva);
        comprobar(NW::threeWay(d, conNueva, suya).machines.size() == 3,
                  "red: una máquina añadida aquí se añade");
        // The preferred address is not a change of the network.
        mio.preferredAddress["u-unib"] = "10.0.0.9";
        NW::toClientConfig(d, mio, "u-fc16", cfg, tr);
        comprobar(NW::sameContent(NW::fromMaterialized(d, cfg, tr, mio, sinUid), d),
                  "red: la dirección preferida de este ordenador no cambia la red");
        const NW::LocalSettings l2 = NW::localFromJson(NW::localToJson(mio));
        comprobar(l2.preferredAddress.at("u-unib") == "10.0.0.9", "red: local.json ida y vuelta");
    }

    // The pull-only credential cannot read nor write the network's configuration.
    comprobar(!zfsmgr::base::peers::pullerMayCall("--net-get", {})
                  && !zfsmgr::base::peers::pullerMayCall("--net-put", {"0", "x"})
                  && !zfsmgr::base::peers::pullerMayCall("--net-offer", {"x"}),
              "red: la credencial de traer no toca la red");
}

struct Caso {
    const char* nombre;
    void (*correr)();
};
// `create … --opts-as`: which options of another pool are copied, and the line offered back.
void caso57() {
    namespace PL = zfsmgr::commands::pools;
    const std::vector<PL::SourcedProperty> pool = {
        {"ashift", "12", "local"},
        {"autotrim", "on", "LOCAL"},
        {"compatibility", "openzfs-2.4-linux", "local"},
        {"feature@zstd_compress", "active", "local"},
        {"altroot", "/mnt", "local"},
        {"cachefile", "none", "local"},
        {"failmode", "wait", "default"},
        {"autoexpand", "off", "local"},
    };
    const std::vector<PL::SourcedProperty> raiz = {
        {"compression", "zstd-19", "local"},
        {"mountpoint", "/srv/old", "local"},
        {"encryption", "aes-256-gcm", "local"},
        {"org.zfsmgr:schedule-daily", "7", "local"},
        {"acltype", "posix", "local"},
        {"atime", "on", "default"},
        {"comment", "two words", "local"},
        {"atime", "on", "local"},
        {"xattr", "sa", "local"},
    };
    const PL::CopiedOptions o =
        PL::optionsToCopy(pool, raiz, [](const std::string& p) { return p != "acltype"; });
    using KV = std::vector<std::pair<std::string, std::string>>;
    comprobar(o.pool == KV{{"ashift", "12"}, {"autotrim", "on"}, {"compatibility", "openzfs-2.4"}},
              "opts-as: the pool's local properties, without features or import-time ones");
    // xattr=sa stays: its default differs by platform, so it is never assumed.
    comprobar(o.rootFs == KV{{"compression", "zstd-19"}, {"comment", "two words"}, {"xattr", "sa"}},
              "opts-as: root properties, without mountpoint, encryption, user ones or unsupported");
    comprobar(o.skipped.size() == 6, "opts-as: what is left out is said",
              std::to_string(o.skipped.size()));

    const std::string linea =
        "create tank2 mirror sda \"sdb x\" --opts-as zfsm://nas/tank -o ashift=9";
    const std::string nueva = PL::rewriteWithOptions(linea, o, {{"-o", "ashift=9"}});
    igual(nueva,
          std::string("create tank2 mirror sda \"sdb x\" -o ashift=9 -o autotrim=on "
                      "-o compatibility=openzfs-2.4 -O compression=zstd-19 "
                      "-O \"comment=two words\" -O xattr=sa"),
          "opts-as: the line drops --opts-as, keeps what was typed and adds the rest");

    // compatibility: the platform's name of a 2.2+ file is the generic one —Windows has only
    // that—; older ones and lists keep the rest as they are.
    const auto compat = [](const std::string& v) {
        const PL::CopiedOptions c = PL::optionsToCopy({{"compatibility", v, "local"}}, {}, {});
        return c.pool.empty() ? std::string() : c.pool.front().second;
    };
    igual(compat("openzfs-2.4-linux"), std::string("openzfs-2.4"), "compatibility: 2.4-linux");
    igual(compat("openzfs-2.2-freebsd"), std::string("openzfs-2.2"), "compatibility: 2.2-freebsd");
    igual(compat("openzfs-2.1-linux"), std::string("openzfs-2.1-linux"),
          "compatibility: before 2.2 the files differ, and it stays");
    igual(compat("openzfs-2.3-linux,grub2"), std::string("openzfs-2.3,grub2"),
          "compatibility: each name of a list");
}

// GSA: the target prune after a recursive receive, which already removed what the source
// no longer has.
void caso58() {
    namespace G = zfsmgr::base::gsa;
    const std::vector<std::string> plan = {"GSA-daily-20261013-093056",
                                           "GSA-daily-20261012-000000"};
    comprobar(G::stillToPrune(plan, {"GSA-daily-20261014-000418", "GSA-daily-20261012-000000"})
                  == std::vector<std::string>{"GSA-daily-20261012-000000"},
              "stillToPrune: only what is still on the target");
    comprobar(G::stillToPrune(plan, {}).empty(), "stillToPrune: nothing left, nothing to prune");
    comprobar(G::stillToPrune({}, {"GSA-daily-20261014-000418"}).empty(),
              "stillToPrune: nothing planned, nothing pruned");
}

// The data key (phase 1 of opening with a YubiKey): secrets under a random key, kept wrapped
// with the master password in a slot. Creating it, opening, a wrong or empty password,
// changing the password without re-encrypting anything, and migrating the format before.
void caso59() {
    namespace ST = zfsmgr::base::store;
    namespace J = zfsmgr::base::json;
    using zfsmgr::base::SecretCipher;
    const std::string dir = "/tmp/zfsmgr-base-test-clave";
    std::filesystem::remove_all(dir);
    ST::Warning av;
    std::string dek;

    comprobar(ST::unlockWithPassword(dir, "", dek, av) && dek.empty(),
              "clave: sin nada cifrado y sin contrasena, no hay maestra");
    comprobar(!ST::hasMasterSlots(dir), "clave: y no se escribe nada");
    comprobar(ST::unlockWithPassword(dir, "uno", dek, av) && dek.size() == 43,
              "clave: la primera contrasena crea una clave de 32 bytes");
    comprobar(ST::hasMasterSlots(dir) && ST::hasSomethingEncrypted(dir),
              "clave: con su ranura, que cuenta como algo cifrado");
    std::string otra;
    comprobar(ST::unlockWithPassword(dir, "uno", otra, av) && otra == dek,
              "clave: la misma contrasena abre la misma clave");
    comprobar(
        !ST::unlockWithPassword(dir, "dos", otra, av) && av.reason == ST::Reason::CannotDecrypt,
        "clave: otra contrasena no abre, y dice que no descifra");
    comprobar(!ST::unlockWithPassword(dir, "", otra, av), "clave: vacia tampoco");

    // A secret stored with the key, not the password.
    std::string cifrado;
    std::string err;
    comprobar(SecretCipher::encryptEncv1("secreto", dek, cifrado, err), "clave: se cifra con ella");
    J::Value cfg = ST::readConfig(dir, av);
    J::Value conexion;
    conexion.set("id", J::Value(std::string("nas")));
    conexion.set("password", J::Value(cifrado));
    cfg.set("connections", J::Value(J::Array{conexion}));
    comprobar(ST::writeConfig(dir, cfg, av), "clave: una conexion con su contrasena");
    comprobar(ST::unlockWithPassword(dir, "uno", otra, av) && otra == dek,
              "clave: y se sigue abriendo, comprobando que abre todo");

    comprobar(ST::setMasterPassword(dir, dek, "dos", av), "clave: cambiar la contrasena");
    comprobar(ST::unlockWithPassword(dir, "dos", otra, av) && otra == dek,
              "clave: la nueva abre la MISMA clave");
    comprobar(!ST::unlockWithPassword(dir, "uno", otra, av), "clave: la vieja ya no");
    comprobar(ST::readConfig(dir, av)["connections"].toArray()[0]["password"].toString() == cifrado,
              "clave: y el secreto no se ha recifrado");
    comprobar(
        !ST::setMasterPassword(dir, dek, "", av) && av.reason == ST::Reason::NewMasterPasswordEmpty,
        "clave: una contrasena nueva vacia se rechaza");

    // A key's slot, with the 32 bytes a key would give (fixed here: no key in a test).
    std::string sal;
    comprobar(ST::keySalt(dir, sal, av) && sal.size() == 32, "llave: la sal, 32 bytes");
    std::string sal2;
    comprobar(ST::keySalt(dir, sal2, av) && sal2 == sal, "llave: y siempre la misma");
    const std::string secreto(32, '\x5a');
    const std::string credencial = "credencial-de-prueba";
    comprobar(ST::addKeySlot(dir, dek, "YubiKey", credencial, false, secreto, av),
              "llave: se anade su ranura");
    comprobar(ST::keySlots(dir).size() == 1 && ST::keySlots(dir)[0].label == "YubiKey"
                  && ST::keySlots(dir)[0].credentialId == credencial,
              "llave: y se lista con su nombre y su credencial");
    comprobar(ST::addKeySlot(dir, dek, "YubiKey", credencial, false, secreto, av)
                  && ST::keySlots(dir).size() == 1,
              "llave: registrar la misma otra vez no la duplica");
    comprobar(ST::unlockWithKeySecret(dir, credencial, secreto, otra, av) && otra == dek,
              "llave: su secreto abre la clave");
    comprobar(!ST::unlockWithKeySecret(dir, credencial, std::string(32, '\x5b'), otra, av),
              "llave: otro secreto no");
    comprobar(!ST::unlockWithKeySecret(dir, "otra-credencial", secreto, otra, av),
              "llave: ni una credencial que no esta");
    comprobar(ST::setMasterPassword(dir, dek, "tres", av)
                  && ST::unlockWithKeySecret(dir, credencial, secreto, otra, av) && otra == dek,
              "llave: cambiar la contrasena no la toca");
    const std::size_t n = ST::keySlots(dir)[0].index;
    comprobar(ST::removeKeySlot(dir, n, av) && ST::keySlots(dir).empty(), "llave: se quita");
    comprobar(!ST::removeKeySlot(dir, 0, av), "llave: la ranura de la contrasena no se quita");
    comprobar(ST::unlockWithPassword(dir, "tres", otra, av) && otra == dek,
              "llave: y la contrasena sigue abriendo");

    // The format before: the password itself encrypts the secrets.
    const std::string vieja = "/tmp/zfsmgr-base-test-clave-vieja";
    std::filesystem::remove_all(vieja);
    std::string pw;
    comprobar(SecretCipher::encryptEncv1("de-antes", "maestra", pw, err),
              "migrar: secreto de antes");
    J::Value c2;
    c2.set("id", J::Value(std::string("nas")));
    c2.set("password", J::Value(pw));
    J::Value cfg2;
    cfg2.set("connections", J::Value(J::Array{c2}));
    comprobar(ST::writeConfig(vieja, cfg2, av), "migrar: config de antes");
    comprobar(!ST::unlockWithPassword(vieja, "otra", dek, av) && !ST::hasMasterSlots(vieja),
              "migrar: una contrasena que no abre no migra nada");
    comprobar(ST::unlockWithPassword(vieja, "maestra", dek, av) && dek.size() == 43,
              "migrar: la buena abre y da una clave nueva");
    comprobar(ST::hasMasterSlots(vieja), "migrar: con su ranura");
    std::string claro;
    const std::string ahora =
        ST::readConfig(vieja, av)["connections"].toArray()[0]["password"].toString();
    comprobar(SecretCipher::decryptEncv1(ahora, dek, claro, err) && claro == "de-antes",
              "migrar: el secreto ahora va bajo la clave");
    comprobar(!SecretCipher::decryptEncv1(ahora, "maestra", claro, err),
              "migrar: y ya no bajo la contrasena");
    comprobar(std::filesystem::exists(ST::configPath(vieja) + ".antes-de-clave"),
              "migrar: dejando copia de antes");
    std::string otraVez;
    comprobar(ST::unlockWithPassword(vieja, "maestra", otraVez, av) && otraVez == dek,
              "migrar: abrir otra vez no vuelve a migrar");
    std::filesystem::remove_all(dir);
    std::filesystem::remove_all(vieja);
}

// One session per machine: the lock the CLI's shell and the interface take.
void caso60() {
    namespace S = zfsmgr::base::session;
    const std::string ruta = "/tmp/zfsmgr-base-test-session.lock";
    ::unlink(ruta.c_str());
    ::setenv("ZFSMGR_SESSION_LOCK", ruta.c_str(), 1);

    S::Lock a;
    S::Holder h;
    std::string det;
    comprobar(a.acquire("cli", h, det) == S::Acquire::Held && a.held(),
              "sesion: la primera la toma");
    struct ::stat st{};
    comprobar(::stat(ruta.c_str(), &st) == 0 && (st.st_mode & 0777) == 0666,
              "sesion: el fichero lo puede abrir cualquier usuario");
    S::Lock b;
    comprobar(b.acquire("gui", h, det) == S::Acquire::Busy && !b.held(),
              "sesion: la segunda encuentra la primera");
    comprobar(h.kind == "cli" && h.pid == ::getpid() && h.user == S::currentUser() && h.since > 0,
              "sesion: y sabe quien la tiene");
    a.release();
    comprobar(b.acquire("gui", h, det) == S::Acquire::Held, "sesion: suelta, la toma otra");
    b.release();

    // A process that dies lets go by itself, and a hung one is closed by stop().
    int tubo[2];
    comprobar(::pipe(tubo) == 0, "sesion: tubo");
    const pid_t hijo = ::fork();
    if (hijo == 0) {
        ::close(tubo[0]);
        S::Lock c;
        S::Holder x;
        std::string d;
        const bool ok = c.acquire("gui", x, d) == S::Acquire::Held;
        const char r = ok ? '1' : '0';
        (void)!::write(tubo[1], &r, 1);
        ::signal(SIGTERM, SIG_IGN);  // hung: only SIGKILL ends it
        for (;;) {
            ::pause();
        }
    }
    ::close(tubo[1]);
    char r = 0;
    (void)!::read(tubo[0], &r, 1);
    ::close(tubo[0]);
    comprobar(r == '1', "sesion: el hijo la toma");
    S::Lock d;
    comprobar(d.acquire("cli", h, det) == S::Acquire::Busy && h.pid == hijo && h.kind == "gui",
              "sesion: la tiene el hijo");
    S::Holder viejo = h;
    viejo.since -= 1;
    comprobar(S::stop(viejo, det) == S::Stop::Failed, "sesion: no se cierra a otro que el escrito");
    comprobar(S::stop(h, det) == S::Stop::Stopped, "sesion: colgado, se cierra a la fuerza");
    int estado = 0;
    ::waitpid(hijo, &estado, 0);
    comprobar(WIFSIGNALED(estado) && WTERMSIG(estado) == SIGKILL, "sesion: con SIGKILL");
    comprobar(d.acquire("cli", h, det) == S::Acquire::Held, "sesion: y queda libre");
    d.release();

    // A link waiting in /tmp is not followed.
    ::unlink(ruta.c_str());
    (void)!::symlink("/tmp/zfsmgr-base-test-session.target", ruta.c_str());
    comprobar(d.acquire("cli", h, det) == S::Acquire::Failed, "sesion: un enlace no se sigue");
    ::unlink(ruta.c_str());
    ::unsetenv("ZFSMGR_SESSION_LOCK");

    // Presence in the daemons: what is sent, in the order the daemon reads it.
    namespace PET = zfsmgr::commands::requests;
    comprobar(PET::sessionAnnounce("id1", "gui", "fc16", "ana", 42, 1700000000)
                  == std::vector<std::string>{"--session-announce", "id1", "gui", "fc16", "ana",
                                              "42", "1700000000"},
              "sesion: el anuncio lleva sus seis datos");
    comprobar(PET::sessionLeave("id1") == std::vector<std::string>{"--session-leave", "id1"},
              "sesion: la despedida, su id");
    comprobar(PET::sessionList() == std::vector<std::string>{"--session-list"},
              "sesion: la lista, nada");
    comprobar(!S::hostName().empty() && S::hostName().find('.') == std::string::npos,
              "sesion: el nombre de la maquina, sin dominio");

    // What the daemons answer, merged.
    namespace SS = zfsmgr::commands::sessions;
    const std::string deLocal =
        "SESSION={\"id\":\"a1\",\"kind\":\"cli\",\"host\":\"unib\",\"user\":\"ana\","
        "\"pid\":77,\"since\":1700000000,\"seen_ago\":12}\n"
        "SESSION=esto no es json\n"
        "SESSION={\"id\":\"b2\",\"kind\":\"gui\",\"host\":\"fc16\",\"user\":\"ana\","
        "\"pid\":5,\"since\":1700000100,\"seen_ago\":3}\n"
        "SESSIONS_COUNT=2\n";
    const std::string deUnib =
        "SESSION={\"id\":\"a1\",\"kind\":\"cli\",\"host\":\"unib\",\"user\":\"ana\","
        "\"pid\":77,\"since\":1700000000,\"seen_ago\":4}\nSESSIONS_COUNT=1\n";
    std::vector<SS::Session> todas = SS::parseList(deLocal, "local");
    comprobar(todas.size() == 2 && todas[0].pid == 77
                  && todas[0].machines == std::vector<std::string>{"local"},
              "sesiones: se leen, y la linea ilegible se salta");
    SS::merge(todas, SS::parseList(deUnib, "unib"));
    comprobar(todas.size() == 2 && todas[0].seenAgo == 4
                  && todas[0].machines == std::vector<std::string>{"local", "unib"},
              "sesiones: la misma desde dos maquinas es una, con las dos y lo mas reciente");
    const auto otras = SS::othersThan(todas, "fc16");
    comprobar(otras.size() == 1 && otras[0].id == "a1", "sesiones: la de esta maquina es esta");

    // What a daemon may end on request: an interactive ZFSMgr, never anything else.
    comprobar(S::isSessionProgram("/usr/local/bin/zfsmgr-cli")
                  && S::isSessionProgram("/usr/bin/zfsmgr-gui")
                  && S::isSessionProgram("/Applications/ZFSMgr.app/Contents/MacOS/ZFSMgr")
                  && S::isSessionProgram("C:\\Program Files\\ZFSMgr\\zfsmgr-cli.exe"),
              "sesion: la interfaz y el CLI, en las cuatro plataformas");
    comprobar(!S::isSessionProgram("/usr/local/libexec/zfsmgr-agent")
                  && !S::isSessionProgram("/usr/bin/sleep") && !S::isSessionProgram(""),
              "sesion: el agente y lo demas, no");
    comprobar(S::processImage(::getpid()).find("zfsmgr_base_test") != std::string::npos,
              "sesion: el ejecutable de un proceso");
    comprobar(S::processImage(0).empty(), "sesion: sin proceso, nada");

    // A program that ends without reading what it was given —a remote «sudo: not found» with
    // the agent binary on its input— must not leave this side waiting: it spun until the idle
    // timeout, 5 minutes (2026-11-23).
    {
        // As the CLI and the agent run: a write to a reader that is gone is EPIPE, not death.
        const auto antes = ::signal(SIGPIPE, SIG_IGN);
        const auto t0 = std::chrono::steady_clock::now();
        const auto r = zfsmgr::base::runExecStream(
            // It waits a moment so the pipe is FULL when it ends: then a pipe never says POLLOUT
            // again, only POLLERR, which is what was missed.
            "/bin/sh", {"-c", "echo 'sh: sudo: not found' >&2; sleep 0.3; exit 127"},
            std::string(8 * 1024 * 1024, 'x'), 20000, {});
        const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                            std::chrono::steady_clock::now() - t0)
                            .count();
        comprobar(ms < 3000 && r.rc == 127, "proceso: el que no lee su entrada no deja esperando");
        comprobar(zfsmgr::base::helpers::looksLikeSudoMissing(r.err),
                  "proceso: y su «sudo: not found» se reconoce");
        ::signal(SIGPIPE, antes);
    }
    comprobar(
        zfsmgr::base::helpers::looksLikeSudoMissing("bash: sudo: command not found")
            && !zfsmgr::base::helpers::looksLikeSudoMissing("sudo: 1 incorrect password attempt"),
        "sudo: que falte no es que la contrasena este mal");
}

const Caso kCasos[] = {
    {"trim", caso01},
    {"replaceAll", caso02},
    {"format", caso03},
    {"shSingleQuote", caso04},
    {"daemonpayload", caso05},
    {"recortes por CARACTER, no por byte", caso06},
    {"caja ASCII, y SOLO ASCII", caso07},
    {"contains / startsWith / endsWith / indexOf", caso08},
    {"simplify", caso09},
    {"split / join", caso10},
    {"helpers portados a mano desde mwhelpers", caso11},
    {"lo que se apoya en ConnectionProfile", caso12},
    {"caja UTF-8", caso13},
    {"secretos", caso14},
    {"letras de unidad", caso15},
    {"particiones protegidas", caso16},
    {"troceo POSIX", caso17},
    {"el secreto no debe llegar al registro", caso18},
    {"lo que ahora va con std", caso19},
    {"Enmascarado de la SALIDA, que es otra cosa que la orden.", caso20},
    {"Los avisos del transporte, que son PROSA y por eso no los redacta esta capa.", caso21},
    {"El analizador DESESCAPA. Es la propiedad de la que depende la persistencia de", caso22},
    {"Como se nombra un extremo de `cp`", caso23},
    {"La version MINIMA de OpenZFS, que decide si se deja instalar el agente.", caso24},
    {"JSON", caso25},
    {"base64", caso26},
    {"cifrado de los secretos de la configuracion", caso27},
    {"traduccion entre ConnectionProfile y el JSON de disco", caso28},
    {"abrir secretos y fundir el almacen de confianza", caso29},
    {"los analizadores de listings", caso30},
    {"el destino de la programacion", caso31},
    {"por dónde van los bytes, y desde dónde se reanuda", caso32},
    {"los permisos delegados", caso33},
    {"una respuesta LENTA no se da por perdida", caso34},
    {"el puerto local de un tunel nunca es uno de los NUESTROS", caso35},
    {"qué propiedad se puede escribir encima", caso36},
    {"el guion que instala el daemon", caso37},
    {"guardar un perfil", caso38},
    {"varios procesos sobre los mismos ficheros", caso39},
    {"versiones del agente", caso40},
    {"ficheros del almacen y motivos tipificados", caso41},
    {"analizadores de la respuesta al refrescar", caso42},
    {"ejecución de procesos con retroalimentación", caso43},
    {"zfsm", caso44},
    {"transportcmd", caso45},
    {"Las piezas que sostienen un tunel", caso46},
    {"El transporte de alto nivel. Lo que necesita una maquina se probo aparte, contra", caso47},
    {"Las banderas de `zfs send` que se dejan llegar al mandato.", caso48},
    {"Las instantáneas programadas", caso49},
    {"parseHumanSize", caso50},
    {"parseDedupDdt", caso51},
    {"El servicio de FreeBSD suelta los descriptores de quien lo arranca.", caso52},
    {"sshHostKeyChanged", caso53},
    {"SIGPIPE", caso54},
    {"Patrones de las URL", caso55},
    {"compresión de los ficheros de `send`", caso56},
    {"create --opts-as", caso57},
    {"GSA stillToPrune", caso58},
    {"la clave de datos y sus ranuras", caso59},
    {"una sesion por maquina", caso60},
    {"la configuracion de la red", caso61},
};

}  // namespace

int main(int argc, char* argv[]) {
    const std::string filtro = argc > 1 ? argv[1] : std::string();
    int corridos = 0;
    for (const Caso& c : kCasos) {
        if (!filtro.empty() && std::string(c.nombre).find(filtro) == std::string::npos) {
            continue;
        }
        g_casoActual = c.nombre;
        c.correr();
        ++corridos;
    }
    if (corridos == 0) {
        std::fprintf(stderr, "ningún caso casa con «%s»\n", filtro.c_str());
        return 2;
    }
    std::fprintf(stderr, "%d pasados, %d fallos\n", pasados, fallos);
    return fallos == 0 ? 0 : 1;
}
