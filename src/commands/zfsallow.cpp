#include "zfsallow.h"
#include "i18n.h"

#include "strutil.h"

namespace zfsmgr::base::zfsallow {

const char* zfsSectionTitle(Scope a) {
    switch (a) {
        case Scope::Local:               return "Local permissions";
        case Scope::Descendants:       return "Descendent permissions";
        case Scope::LocalAndDescendants: return "Local+Descendent permissions";
        case Scope::OnCreate:             return "Create time permissions";
        case Scope::Set:            return "Permission sets";
    }
    return "";
}

const char* zfsToken(Who q) {
    switch (q) {
        case Who::User:  return "user";
        case Who::Group:    return "group";
        case Who::Everyone:    return "everyone";
        case Who::Set: return "set";
    }
    return "";
}

std::vector<Entry> parse(const std::string& salida) {
    std::vector<Entry> out;
    // El alcance viene del TÍTULO de la sección, así que hay que llevarlo mientras se leen
    // las líneas de debajo. Una línea suelta no dice a qué sección pertenece.
    Scope actual = Scope::LocalAndDescendants;
    bool dentroDeSeccion = false;
    for (const std::string& cruda : split(salida, "\n", false)) {
        const std::string linea = trim(cruda);
        if (linea.empty() || startsWith(linea, "----")) {
            continue;
        }
        const std::string bajo = toLowerAscii(linea);
        if (bajo == "permission sets:") {
            actual = Scope::Set;
            dentroDeSeccion = true;
            continue;
        }
        if (bajo == "local permissions:") {
            actual = Scope::Local;
            dentroDeSeccion = true;
            continue;
        }
        if (bajo == "descendent permissions:") {
            actual = Scope::Descendants;
            dentroDeSeccion = true;
            continue;
        }
        if (bajo == "local+descendent permissions:") {
            actual = Scope::LocalAndDescendants;
            dentroDeSeccion = true;
            continue;
        }
        if (bajo == "create time permissions:") {
            actual = Scope::OnCreate;
            dentroDeSeccion = true;
            continue;
        }
        if (!dentroDeSeccion) {
            continue;   // algo antes de la primera sección: no es una entrada
        }
        // «user linarese create,mount», «everyone mount», «@basico hold,snapshot».
        const std::vector<std::string> trozos = split(linea, " ", true);
        if (trozos.empty()) {
            continue;
        }
        Entry e;
        e.scope = actual;
        std::string listaPermisos;
        const std::string primero = toLowerAscii(trozos[0]);
        if (primero == "user" && trozos.size() >= 3) {
            e.who = Who::User;
            e.name = trozos[1];
            listaPermisos = trozos[2];
        } else if (primero == "group" && trozos.size() >= 3) {
            e.who = Who::Group;
            e.name = trozos[1];
            listaPermisos = trozos[2];
        } else if (primero == "everyone" && trozos.size() >= 2) {
            e.who = Who::Everyone;
            listaPermisos = trozos[1];
        } else if (startsWith(trozos[0], "@") && trozos.size() >= 2) {
            e.who = Who::Set;
            e.name = trozos[0];
            listaPermisos = trozos[1];
        } else if (actual == Scope::OnCreate) {
            // «Create time permissions» no nombra a nadie: su línea es solo la lista de
            // permisos, sin «user» ni nada delante. Sin este caso se saltaba entera y esos
            // permisos —los que hereda quien cree un descendiente— no salían por ninguna
            // parte.
            e.who = Who::Everyone;
            listaPermisos = trozos[0];
        } else {
            continue;   // una línea que no se entiende no se inventa
        }
        for (const std::string& p : split(listaPermisos, ",", true)) {
            e.permissions.push_back(trim(p));
        }
        if (e.permissions.empty()) {
            continue;
        }
        out.push_back(e);
    }
    return out;
}

}  // namespace zfsmgr::base::zfsallow
