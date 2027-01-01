#include "snapshots.h"

#include "strutil.h"

#include <cctype>

namespace zfsmgr::commands::snapshots {

namespace B = zfsmgr::base;

std::string scopeFlag(Scope a) {
    switch (a) {
        case Scope::Only:          return {};
        case Scope::Descendants: return "r";
        case Scope::Dependents:  return "R";
    }
    return {};
}

bool reachesBeyondTarget(Scope a) {
    return a != Scope::Only;
}

bool isSnapshot(const std::string& objeto) {
    return objeto.find('@') != std::string::npos;
}

std::string snapshotName(const std::string& dataset, const std::string& nombre) {
    const std::string n = B::trim(nombre);
    if (n.empty()) {
        return {};
    }
    if (n.find('@') != std::string::npos) {
        return n;
    }
    const std::string ds = B::trim(dataset);
    if (ds.empty()) {
        return {};
    }
    return ds + "@" + n;
}

bool isBookmark(const std::string& objeto) {
    return objeto.find('#') != std::string::npos;
}

namespace {

// A component of a ZFS name: what `zfs_namecheck.c` allows.
bool componenteValido(const std::string& c) {
    if (c.empty()) {
        return false;
    }
    for (const unsigned char ch : c) {
        if (!(std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == ':' || ch == ' ')) {
            return false;
        }
    }
    return true;
}

bool datasetValido(const std::string& ds) {
    if (ds.empty() || ds.front() == '/' || ds.back() == '/') {
        return false;
    }
    for (const std::string& c : B::split(ds, "/", false)) {
        if (!componenteValido(c)) {
            return false;
        }
    }
    return true;
}

}  // namespace

std::string bookmarkProblem(const std::string& origen, const std::string& destino) {
    const std::string o = B::trim(origen);
    const std::string d = B::trim(destino);
    const std::size_t marcaO = o.find_first_of("@#");
    const std::size_t marcaD = d.find('#');
    if (marcaO == std::string::npos || o.find_first_of("@#", marcaO + 1) != std::string::npos) {
        return "source";  // not exactly one snapshot or bookmark
    }
    if (marcaD == std::string::npos || d.find_first_of("@#", marcaD + 1) != std::string::npos
        || d.find('@') != std::string::npos) {
        return "target";
    }
    const std::string dsO = o.substr(0, marcaO);
    const std::string dsD = d.substr(0, marcaD);
    if (!datasetValido(dsO) || !componenteValido(o.substr(marcaO + 1))) {
        return "source";
    }
    if (!datasetValido(dsD) || !componenteValido(d.substr(marcaD + 1))) {
        return "target";
    }
    if (dsO != dsD) {
        return "dataset";  // a bookmark lives on the dataset of what it marks
    }
    return {};
}

std::vector<std::string> argvBookmark(const std::string& origen, const std::string& destino) {
    if (!bookmarkProblem(origen, destino).empty()) {
        return {};
    }
    return {"--mutate-zfs-bookmark", B::trim(origen), B::trim(destino)};
}

std::vector<std::string> argvCreateSnapshot(const std::string& dataset,
                                              const std::string& nombre, bool recursiva) {
    const std::string completo = snapshotName(dataset, nombre);
    if (completo.empty()) {
        return {};
    }
    return {"--mutate-zfs-snapshot", completo, recursiva ? "1" : "0"};
}

std::vector<std::string> argvDestroy(const std::string& objeto, bool forzar, Scope alcance) {
    const std::string o = B::trim(objeto);
    if (o.empty()) {
        return {};
    }
    return {"--mutate-zfs-destroy", o, forzar ? "1" : "0", scopeFlag(alcance)};
}

std::vector<std::string> argvRollback(const std::string& instantanea, bool forzar,
                                      Scope alcance) {
    const std::string s = B::trim(instantanea);
    // Sin arroba no es una instantánea, y volver atrás a un dataset no significa nada.
    if (s.empty() || !isSnapshot(s)) {
        return {};
    }
    return {"--mutate-zfs-rollback", s, forzar ? "1" : "0", scopeFlag(alcance)};
}

std::vector<std::string> argvClone(const std::string& instantaneaOrigen,
                                    const std::string& datasetNuevo) {
    const std::string o = B::trim(instantaneaOrigen);
    const std::string n = B::trim(datasetNuevo);
    if (o.empty() || n.empty() || !isSnapshot(o)) {
        return {};
    }
    // Y el destino NO puede llevar arroba: sería clonar sobre una instantánea, que no existe.
    if (isSnapshot(n)) {
        return {};
    }
    return {"--mutate-zfs-clone", o, n};
}

std::vector<std::string> argvZfsClone(const std::string& instantaneaOrigen,
                                       const std::string& datasetNuevo,
                                       const std::vector<std::string>& banderas) {
    const std::string o = B::trim(instantaneaOrigen);
    const std::string n = B::trim(datasetNuevo);
    if (o.empty() || n.empty() || !isSnapshot(o) || isSnapshot(n)) {
        return {};
    }
    std::vector<std::string> out{"clone"};
    for (const std::string& b : banderas) {
        const std::string t = B::trim(b);
        if (!t.empty()) {
            out.push_back(t);
        }
    }
    out.push_back(o);
    out.push_back(n);
    return out;
}

bool isValidTag(const std::string& etiqueta) {
    const std::string t = B::trim(etiqueta);
    if (t.empty()) {
        return false;
    }
    return t.find(' ') == std::string::npos && t.find('@') == std::string::npos
           && t.find('/') == std::string::npos && t.find('\t') == std::string::npos;
}

namespace {

// Comprueba el par y devuelve false si no sirve. Se comparte entre las cuatro formas.
bool parValido(const std::string& etiqueta, const std::string& instantanea) {
    return isValidTag(etiqueta) && !B::trim(instantanea).empty()
           && isSnapshot(B::trim(instantanea));
}

}  // namespace

namespace {

std::vector<std::string> argvZfsRetencion(const char* sub, const std::string& etiqueta,
                                          const std::string& instantanea, bool recursivo) {
    if (!parValido(etiqueta, instantanea)) {
        return {};
    }
    std::vector<std::string> out{sub};
    if (recursivo) {
        out.push_back("-r");
    }
    out.push_back(B::trim(etiqueta));
    out.push_back(B::trim(instantanea));
    return out;
}

}  // namespace

std::vector<std::string> argvZfsHold(const std::string& etiqueta,
                                        const std::string& instantanea, bool recursivo) {
    return argvZfsRetencion("hold", etiqueta, instantanea, recursivo);
}

std::vector<std::string> argvZfsRelease(const std::string& etiqueta,
                                       const std::string& instantanea, bool recursivo) {
    return argvZfsRetencion("release", etiqueta, instantanea, recursivo);
}

}  // namespace zfsmgr::commands::snapshots
