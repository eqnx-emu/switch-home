#include "shortcuts.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <sys/stat.h>

namespace shortcuts
{
namespace
{

std::string trim(const std::string& text)
{
    size_t start = 0, end = text.size();
    while (start < end && std::isspace((unsigned char)text[start]))
        start++;
    while (end > start && std::isspace((unsigned char)text[end - 1]))
        end--;
    return text.substr(start, end - start);
}

// O id vira nome de arquivo da capa (icons/<id>.jpg): so letras, numeros, - e _.
std::string sanitizeId(const std::string& raw)
{
    std::string id;
    for (char c : raw)
        id += (std::isalnum((unsigned char)c) || c == '-' || c == '_') ? c : '_';
    return id;
}

// Uma linha do .ini nao pode ter quebra de linha.
std::string oneLine(const std::string& text)
{
    std::string out;
    for (char c : text)
        out += (c == '\r' || c == '\n') ? ' ' : c;
    return trim(out);
}

bool lowerEquals(const std::string& a, const char* b)
{
    if (a.size() != std::strlen(b))
        return false;
    for (size_t i = 0; i < a.size(); i++)
        if (std::tolower((unsigned char)a[i]) != b[i])
            return false;
    return true;
}

// Entrada valida: tem id e destino. Sem "type", o tipo vem da chave usada (url/nro).
void finish(Shortcut& current, std::vector<Shortcut>& out)
{
    if (current.id.empty() || current.target.empty())
        return;
    if (current.name.empty())
        current.name = current.kind == Kind::Site ? current.target : current.id;
    for (const auto& other : out)
        if (other.id == current.id)
            return; // id repetido: vale o primeiro
    out.push_back(current);
}

bool write(const std::vector<Shortcut>& list)
{
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/switch-home", 0777);
    std::string tmp = std::string(FILE_PATH) + ".tmp";
    FILE* file      = std::fopen(tmp.c_str(), "w");
    if (!file)
        return false;
    bool ok = std::fputs("# Atalhos do Switch Home (type=site com url=, ou type=homebrew com nro= e args=)\n", file) >= 0;
    for (const auto& s : list)
    {
        ok = ok && std::fprintf(file, "\n[%s]\n", s.id.c_str()) > 0;
        ok = ok && std::fprintf(file, "type=%s\n", s.kind == Kind::Site ? "site" : "homebrew") > 0;
        ok = ok && std::fprintf(file, "name=%s\n", oneLine(s.name).c_str()) > 0;
        if (s.kind == Kind::Site)
            ok = ok && std::fprintf(file, "url=%s\n", oneLine(s.target).c_str()) > 0;
        else
        {
            ok = ok && std::fprintf(file, "nro=%s\n", oneLine(s.target).c_str()) > 0;
            ok = ok && std::fprintf(file, "args=%s\n", oneLine(s.args).c_str()) > 0;
        }
    }
    ok = std::fclose(file) == 0 && ok;
    if (!ok)
    {
        std::remove(tmp.c_str());
        return false;
    }
    std::remove(FILE_PATH); // rename no FAT nao sobrescreve
    return std::rename(tmp.c_str(), FILE_PATH) == 0;
}

} // namespace

std::vector<Shortcut> load()
{
    std::vector<Shortcut> out;
    FILE* file = std::fopen(FILE_PATH, "r");
    if (!file)
    {
        // Desligou entre apagar o .ini e renomear o .tmp: recupera o .tmp.
        std::string tmp = std::string(FILE_PATH) + ".tmp";
        if (std::rename(tmp.c_str(), FILE_PATH) == 0)
            file = std::fopen(FILE_PATH, "r");
    }
    if (!file)
        return out;

    Shortcut current;
    bool typed = false;
    char buffer[4096];
    while (std::fgets(buffer, sizeof buffer, file))
    {
        std::string line = trim(buffer);
        if (line.rfind("\xEF\xBB\xBF", 0) == 0) // UTF-8 com BOM (alguns editores no PC)
            line = trim(line.substr(3));
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;
        if (line.front() == '[' && line.back() == ']')
        {
            finish(current, out);
            current    = Shortcut {};
            typed      = false;
            current.id = sanitizeId(trim(line.substr(1, line.size() - 2)));
            continue;
        }
        size_t equals = line.find('=');
        if (equals == std::string::npos || current.id.empty())
            continue;
        std::string key   = trim(line.substr(0, equals));
        std::string value = trim(line.substr(equals + 1));
        if (lowerEquals(key, "type"))
        {
            typed        = true;
            current.kind = lowerEquals(value, "homebrew") || lowerEquals(value, "nro") ? Kind::Homebrew : Kind::Site;
        }
        else if (lowerEquals(key, "name"))
            current.name = value;
        else if (lowerEquals(key, "url"))
        {
            current.target = value;
            if (!typed)
                current.kind = Kind::Site;
            typed = true;
        }
        else if (lowerEquals(key, "nro"))
        {
            current.target = value;
            if (!typed)
                current.kind = Kind::Homebrew;
            typed = true;
        }
        else if (lowerEquals(key, "args"))
            current.args = value;
    }
    finish(current, out);
    std::fclose(file);

    // Homebrew sem "sdmc:" (escrito no PC como /switch/app.nro): completa.
    for (auto& s : out)
        if (s.kind == Kind::Homebrew && !s.target.empty() && s.target[0] == '/')
            s.target = "sdmc:" + s.target;
    // Site escrito sem https:// no PC.
    for (auto& s : out)
        if (s.kind == Kind::Site)
        {
            std::string url = normalizeUrl(s.target);
            if (!url.empty())
                s.target = url;
        }
    return out;
}

bool add(Shortcut& s)
{
    std::vector<Shortcut> list = load();
    // Id que nao se repete depois de apagar: senao um atalho novo herdaria
    // favorito, pasta e capa (icons/<id>) de um atalho antigo.
    unsigned long stamp = (unsigned long)std::time(nullptr);
    for (unsigned long n = 0;; n++)
    {
        char buffer[32];
        std::snprintf(buffer, sizeof buffer, "a%lx", stamp + n);
        std::string id = buffer;
        bool used      = false;
        for (const auto& other : list)
            used = used || other.id == id;
        if (!used)
        {
            s.id = id;
            break;
        }
    }
    s.name   = oneLine(s.name);
    s.target = oneLine(s.target);
    s.args   = oneLine(s.args);
    list.push_back(s);
    return write(list);
}

bool remove(const std::string& id)
{
    std::vector<Shortcut> list = load();
    size_t before              = list.size();
    for (auto it = list.begin(); it != list.end(); ++it)
        if (it->id == id)
        {
            list.erase(it);
            break;
        }
    return list.size() != before && write(list);
}

std::string pathFor(const std::string& id)
{
    return PREFIX + id;
}

std::string idFromPath(const std::string& path)
{
    size_t length = std::strlen(PREFIX);
    if (path.size() <= length || path.compare(0, length, PREFIX) != 0)
        return "";
    return path.substr(length);
}

std::string normalizeUrl(const std::string& raw)
{
    std::string url = oneLine(raw);
    if (url.empty() || url.find(' ') != std::string::npos)
        return "";
    if (url.find("://") == std::string::npos)
    {
        if (url.find('.') == std::string::npos)
            return "";
        url = "https://" + url;
    }
    return url;
}

} // namespace shortcuts
