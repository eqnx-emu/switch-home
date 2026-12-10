// Loja embutida: catalogo, estado das instalacoes e instalacao/remocao no formato
// da libget (o mesmo do app Homebrew App Store).

#include "store.hpp"
#include "i18n.hpp"
#include "system_applet.hpp"
#include "updater.hpp"

#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <borealis/extern/nlohmann/json.hpp>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <unordered_map>
#include <unordered_set>

#include <mbedtls/md5.h>
#include <minizip/unzip.h>

namespace store
{
namespace
{
// Catalogo no cartao e instalacoes: uma operacao por vez. Sempre antes da rede
// (NetSession), nunca o contrario.
std::mutex g_storeLock;

const std::string ROOT = "sdmc:/";

std::string repoPath() { return std::string(STORE_DIR) + "repo.json"; }
std::string repoTimePath() { return std::string(STORE_DIR) + "repo.time"; }
std::string summaryPath() { return std::string(STORE_DIR) + "summary"; }
std::string tmpDir() { return std::string(STORE_DIR) + "tmp/"; }

bool exists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

std::string lower(std::string value)
{
    std::transform(value.begin(), value.end(), value.begin(), [](unsigned char c) { return (char)std::tolower(c); });
    return value;
}

bool readFile(const std::string& path, std::string& out, size_t max = 512 * 1024)
{
    out.clear();
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return false;
    char buffer[4096];
    size_t n;
    while ((n = fread(buffer, 1, sizeof buffer, file)) > 0)
    {
        if (out.size() + n > max)
        {
            fclose(file);
            out.clear();
            return false;
        }
        out.append(buffer, n);
    }
    fclose(file);
    return true;
}

// Grava inteiro num .part e troca: um arquivo pela metade nunca fica no lugar.
bool writeFile(const std::string& path, const std::string& data)
{
    updater::makeParentDirs(path);
    const std::string part = path + ".part";
    FILE* file             = fopen(part.c_str(), "wb");
    if (!file)
        return false;
    bool ok = fwrite(data.data(), 1, data.size(), file) == data.size();
    ok      = (fclose(file) == 0) && ok;
    if (ok)
    {
        ::remove(path.c_str());
        ok = rename(part.c_str(), path.c_str()) == 0;
    }
    if (!ok)
        ::remove(part.c_str());
    return ok;
}

std::time_t readRepoTime()
{
    std::string text;
    if (!readFile(repoTimePath(), text, 64))
        return 0;
    return (std::time_t)std::strtoll(text.c_str(), nullptr, 10);
}

// "a\\nb" (barra e n literais no texto da loja) -> quebra de linha de verdade.
std::string unescapeLines(const std::string& text)
{
    std::string out;
    out.reserve(text.size());
    for (size_t i = 0; i < text.size(); i++)
    {
        if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == 'n')
        {
            out += '\n';
            i++;
        }
        else if (text[i] != '\r')
            out += text[i];
    }
    return out;
}

int dateKey(const std::string& ddmmyyyy)
{
    int d = 0, m = 0, y = 0;
    if (std::sscanf(ddmmyyyy.c_str(), "%d/%d/%d", &d, &m, &y) != 3)
        return 0;
    return y * 10000 + m * 100 + d;
}

// Leitor do repo.json em fluxo (SAX): nao monta a arvore JSON inteira na memoria.
// full=false guarda so o que a HOME precisa (nome, versao, binario).
class CatalogSax : public nlohmann::json_sax<nlohmann::json>
{
  public:
    CatalogSax(std::vector<Package>& out, bool full)
        : out(out)
        , full(full)
    {
    }

    bool null() override { return true; }
    bool boolean(bool) override { return true; }
    bool number_integer(number_integer_t v) override { return number((long long)v); }
    bool number_unsigned(number_unsigned_t v) override { return number((long long)v); }
    bool number_float(number_float_t v, const string_t&) override { return number((long long)v); }
    bool binary(binary_t&) override { return true; }
    bool string(string_t& v) override
    {
        if (!inPackage || depth != 3)
            return true;
        if (field == "name") cur.name = v;
        else if (field == "version") cur.version = v;
        else if (field == "binary") cur.binary = v;
        else if (field == "title") cur.title = v;
        else if (!full) return true;
        else if (field == "author") cur.author = v;
        else if (field == "category") cur.category = v;
        else if (field == "license") cur.license = v;
        else if (field == "description") cur.description = v;
        else if (field == "details") cur.details = unescapeLines(v);
        else if (field == "changelog") cur.changelog = unescapeLines(v);
        else if (field == "md5") cur.md5 = lower(v);
        else if (field == "sha256") cur.sha256 = lower(v);
        else if (field == "updated")
        {
            cur.updated    = v;
            cur.updatedKey = dateKey(v);
        }
        return true;
    }
    bool start_object(std::size_t) override
    {
        depth++;
        if (inPackages && depth == 3)
        {
            inPackage = true;
            cur       = Package();
        }
        return true;
    }
    bool key(string_t& k) override
    {
        if (depth == 1)
            rootKey = k;
        else if (depth == 3)
            field = k;
        return true;
    }
    bool end_object() override
    {
        if (inPackage && depth == 3)
        {
            inPackage = false;
            if (!cur.name.empty() && cur.name.find('/') == std::string::npos && cur.name.find("..") == std::string::npos)
            {
                if (cur.title.empty())
                    cur.title = cur.name;
                out.push_back(std::move(cur));
            }
        }
        depth--;
        return true;
    }
    bool start_array(std::size_t) override
    {
        depth++;
        if (depth == 2 && rootKey == "packages")
            inPackages = true;
        return true;
    }
    bool end_array() override
    {
        if (depth == 2)
            inPackages = false;
        depth--;
        return true;
    }
    bool parse_error(std::size_t, const std::string&, const nlohmann::detail::exception&) override { return false; }

  private:
    bool number(long long v)
    {
        if (!inPackage || depth != 3)
            return true;
        uint32_t value = v < 0 ? 0 : (uint32_t)std::min<long long>(v, 0xffffffffLL);
        if (field == "filesize") cur.sizeKb = value;
        else if (field == "extracted") cur.extractedKb = value;
        else if (field == "app_dls") cur.downloads = value;
        else if (field == "screens") cur.screens = (int)std::min<uint32_t>(value, 12);
        return true;
    }

    std::vector<Package>& out;
    bool full;
    int depth       = 0;
    bool inPackages = false;
    bool inPackage  = false;
    std::string rootKey, field;
    Package cur;
};

bool parseCatalog(const std::string& path, std::vector<Package>& out, bool full)
{
    out.clear();
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return false;
    std::vector<char> buffer(64 * 1024);
    setvbuf(file, buffer.data(), _IOFBF, buffer.size());
    CatalogSax sax(out, full);
    bool ok = nlohmann::json::sax_parse(file, &sax);
    fclose(file);
    if (!ok)
        out.clear();
    return ok && !out.empty();
}

// Baixa o repo.json para o cache. So troca o atual se o novo for valido.
std::string downloadCatalog()
{
    updater::NetSession net;
    if (!net.ok())
        return tr("Sem internet: conecte o Wi-Fi e tente de novo");
    const std::string part = repoPath() + ".dl";
    std::string error      = updater::downloadFile(std::string(CDN) + "/repo.json", part, {}, nullptr);
    if (!error.empty())
        return error;
    std::vector<Package> probe;
    if (!parseCatalog(part, probe, false))
    {
        ::remove(part.c_str());
        return tr("Catalogo da loja invalido");
    }
    ::remove(repoPath().c_str());
    if (rename(part.c_str(), repoPath().c_str()) != 0)
    {
        ::remove(part.c_str());
        return tr("Falha ao gravar no cartao SD");
    }
    writeFile(repoTimePath(), std::to_string((long long)std::time(nullptr)));
    return "";
}

struct LocalState
{
    bool manifest = false;
    bool info     = false;
    std::string version;
};

std::unordered_map<std::string, LocalState> scanInstalled()
{
    std::unordered_map<std::string, LocalState> map;
    DIR* dir = opendir(GET_DIR);
    if (!dir)
        return map;
    while (struct dirent* entry = readdir(dir))
    {
        std::string name = entry->d_name;
        if (name == "." || name == "..")
            continue;
        const std::string base = std::string(GET_DIR) + name + "/";
        LocalState state;
        state.manifest = exists(base + "manifest.install");
        if (!state.manifest)
            continue;
        std::string text;
        if (readFile(base + "info.json", text, 64 * 1024))
        {
            auto json = nlohmann::json::parse(text, nullptr, false);
            if (json.is_object() && json.contains("version") && json["version"].is_string())
            {
                state.info    = true;
                state.version = json["version"].get<std::string>();
            }
        }
        map[name] = state;
    }
    closedir(dir);
    return map;
}

// ---- Caminhos de pacote

// Caminho relativo a sdmc:/ ja limpo, ou "" se nao serve (absoluto estranho, "..").
std::string cleanPath(std::string path)
{
    while (!path.empty() && (path.back() == '\r' || path.back() == ' ' || path.back() == '\t'))
        path.pop_back();
    std::replace(path.begin(), path.end(), '\\', '/');
    size_t start = path.find_first_not_of("/ ");
    if (start == std::string::npos)
        return "";
    path = path.substr(start);
    if (path.find(':') != std::string::npos)
        return "";
    // Remonta pelos segmentos: "//" e "." somem (o FS do Switch os resolve, e o
    // bloqueio/aviso precisam ver o caminho real). Recusa ".." e segmentos que
    // terminam em '.' ou ' ' (o FS pode cortar e cair em outro nome).
    bool dir = path.back() == '/'; // entrada de pasta do zip continua com a barra
    std::string out;
    size_t pos = 0;
    while (pos <= path.size())
    {
        size_t next     = path.find('/', pos);
        std::string seg = path.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        if (!seg.empty() && seg != ".")
        {
            if (seg == ".." || seg.back() == '.' || seg.back() == ' ')
                return "";
            if (!out.empty())
                out += '/';
            out += seg;
        }
        if (next == std::string::npos)
            break;
        pos = next + 1;
    }
    if (out.empty())
        return "";
    if (dir)
        out += '/';
    return out;
}

// Lugares que a loja nunca grava nem apaga: a propria HOME (exefs/romfs), o
// override do qlaunch, o nucleo do Atmosphere e o registro de pacotes.
const char* blockedReason(const std::string& relative)
{
    std::string p = lower(relative);
    if (p.rfind("switch/switch-home/", 0) == 0 || p.rfind("atmosphere/contents/0100000000001000/", 0) == 0)
        return "Este pacote mexe nos arquivos do proprio Switch Home";
    if (p.rfind("atmosphere/package3", 0) == 0 || p.rfind("atmosphere/stratosphere.romfs", 0) == 0
        || p.rfind("atmosphere/fusee", 0) == 0 || p.rfind("bootloader/", 0) == 0 || p == "payload.bin")
        return "Este pacote atualiza o Atmosphere ou o bootloader: instale pelo PC";
    if (p.rfind("switch/appstore/.get/", 0) == 0)
        return "Este pacote tem um caminho invalido";
    return nullptr;
}

struct Entry
{
    char op = 'U';
    std::string path; // relativo a sdmc:/
};

std::vector<Entry> parseManifest(const std::vector<std::string>& lines)
{
    std::vector<Entry> entries;
    for (const auto& line : lines)
    {
        if (line.size() < 4)
            continue;
        char op = line[0];
        if (op != 'E' && op != 'U' && op != 'G' && op != 'L')
            continue;
        std::string path = cleanPath(line.substr(3));
        if (path.empty() || path.back() == '/')
            continue;
        entries.push_back({ op, path });
    }
    return entries;
}

std::vector<std::string> splitLines(const std::string& text)
{
    std::vector<std::string> lines;
    size_t pos = 0;
    while (pos < text.size())
    {
        size_t next      = text.find('\n', pos);
        std::string line = text.substr(pos, next == std::string::npos ? std::string::npos : next - pos);
        while (!line.empty() && line.back() == '\r')
            line.pop_back();
        if (!line.empty())
            lines.push_back(line);
        if (next == std::string::npos)
            break;
        pos = next + 1;
    }
    return lines;
}

std::string fileMd5(const std::string& path)
{
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return "";
    mbedtls_md5_context ctx;
    mbedtls_md5_init(&ctx);
    mbedtls_md5_starts_ret(&ctx);
    std::vector<unsigned char> buffer(64 * 1024);
    size_t n;
    while ((n = fread(buffer.data(), 1, buffer.size(), file)) > 0)
        mbedtls_md5_update_ret(&ctx, buffer.data(), n);
    bool readOk = !ferror(file);
    fclose(file);
    unsigned char hash[16];
    mbedtls_md5_finish_ret(&ctx, hash);
    mbedtls_md5_free(&ctx);
    if (!readOk)
        return "";
    char hex[33];
    for (int i = 0; i < 16; i++)
        snprintf(hex + i * 2, 3, "%02x", hash[i]);
    return hex;
}

// Arquivo pequeno de dentro do zip (manifest.install, info.json).
bool readZipFile(unzFile zip, const char* name, std::string& out)
{
    out.clear();
    if (unzLocateFile(zip, name, 1) != UNZ_OK)
        return false;
    unz_file_info info {};
    if (unzGetCurrentFileInfo(zip, &info, nullptr, 0, nullptr, 0, nullptr, 0) != UNZ_OK
        || info.uncompressed_size > 256 * 1024)
        return false;
    if (unzOpenCurrentFile(zip) != UNZ_OK)
        return false;
    out.resize(info.uncompressed_size);
    int got = out.empty() ? 0 : unzReadCurrentFile(zip, &out[0], (unsigned)out.size());
    int rc  = unzCloseCurrentFile(zip);
    if (got != (int)out.size() || rc != UNZ_OK)
    {
        out.clear();
        return false;
    }
    return true;
}

std::string packageDir(const std::string& name) { return std::string(GET_DIR) + name + "/"; }

// Remove pastas que ficaram vazias, da mais funda para a mais rasa. Nunca a raiz
// nem pastas de primeiro nivel (switch/, config/, atmosphere/...).
void removeEmptyDirs(const std::set<std::string>& files)
{
    std::set<std::string> dirs;
    for (const auto& file : files)
    {
        std::string dir = file;
        for (;;)
        {
            size_t slash = dir.rfind('/');
            if (slash == std::string::npos)
                break;
            dir = dir.substr(0, slash);
            if (dir.find('/') == std::string::npos)
                break; // primeiro nivel
            dirs.insert(dir);
        }
    }
    std::vector<std::string> ordered(dirs.begin(), dirs.end());
    std::sort(ordered.begin(), ordered.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
    for (const auto& dir : ordered)
        rmdir((ROOT + dir).c_str());
}

void writeSummaryLocked(const std::vector<Package>& packages);
} // namespace

// ---------------------------------------------------------------- catalogo

void refreshStatus(std::vector<Package>& packages)
{
    auto installed = scanInstalled();
    for (auto& package : packages)
    {
        package.installedVersion.clear();
        auto it = installed.find(package.name);
        if (it == installed.end())
        {
            package.status = Status::Get;
            continue;
        }
        package.installedVersion = it->second.version;
        package.status = (!it->second.info || it->second.version != package.version) ? Status::Update : Status::Installed;
    }
}

Catalog loadCatalog(bool force)
{
    std::lock_guard<std::mutex> lock(g_storeLock);
    Catalog catalog;
    std::time_t now  = std::time(nullptr);
    std::time_t when = readRepoTime();
    bool cached      = exists(repoPath());
    if (force || !cached || when <= 0 || now - when > CACHE_AGE || when > now + 3600)
    {
        std::string error = downloadCatalog();
        if (!error.empty())
        {
            sysapp::log("loja: catalogo nao baixou: %s", error.c_str());
            if (!cached)
            {
                catalog.error = error;
                return catalog;
            }
            catalog.warning = tr("Sem internet: mostrando o catalogo salvo");
        }
    }
    if (!parseCatalog(repoPath(), catalog.packages, true))
    {
        catalog.error = tr("Catalogo da loja invalido");
        ::remove(repoTimePath().c_str()); // forca baixar de novo na proxima
        return catalog;
    }
    catalog.fetched = readRepoTime();
    refreshStatus(catalog.packages);
    writeSummaryLocked(catalog.packages);
    sysapp::log("loja: catalogo com %zu pacotes", catalog.packages.size());
    return catalog;
}

std::string iconUrl(const std::string& name) { return std::string(CDN) + "/packages/" + name + "/icon.png"; }
std::string bannerUrl(const std::string& name) { return std::string(CDN) + "/packages/" + name + "/screen.png"; }
std::string screenUrl(const std::string& name, int index)
{
    return std::string(CDN) + "/packages/" + name + "/screen" + std::to_string(index) + ".png";
}
std::string iconCachePath(const std::string& name) { return std::string(STORE_DIR) + "icons/" + name + ".png"; }

void fetchIcons(const std::function<bool(std::string&)>& next, const std::atomic<bool>* cancel,
    const std::function<void(const std::string&, bool)>& done)
{
    // A rede so liga quando aparece o primeiro icone que nao esta no cache.
    std::unique_ptr<updater::NetSession> net;
    std::string name;
    while (next(name))
    {
        if (cancel && cancel->load())
            return;
        const std::string path = iconCachePath(name);
        bool ok = exists(path);
        if (!ok)
        {
            if (!net)
                net = std::make_unique<updater::NetSession>();
            if (net->ok())
            {
                const std::string part = path + ".part";
                if (updater::downloadFile(iconUrl(name), part, {}, cancel).empty())
                {
                    ::remove(path.c_str());
                    ok = rename(part.c_str(), path.c_str()) == 0;
                }
                if (!ok)
                    ::remove(part.c_str());
            }
        }
        done(name, ok);
    }
}

std::string fetchImage(const std::string& url, std::string& bytes)
{
    updater::NetSession net;
    if (!net.ok())
        return tr("Sem internet: conecte o Wi-Fi e tente de novo");
    return updater::fetchToMemory(url, bytes, 30, 4 * 1024 * 1024);
}

// ---------------------------------------------------------------- instalacao

Plan prepare(const Package& package, const std::function<void(int)>& progress, const std::atomic<bool>* cancel)
{
    std::lock_guard<std::mutex> lock(g_storeLock);
    Plan plan;
    plan.zip = tmpDir() + package.name + ".zip";
    {
        updater::NetSession net;
        if (!net.ok())
        {
            plan.error = tr("Sem internet: conecte o Wi-Fi e tente de novo");
            return plan;
        }
        std::string url = std::string(CDN) + "/zips/" + package.name + ".zip";
        plan.error      = updater::downloadFile(url, plan.zip, progress, cancel, 0, 90);
        if (!plan.error.empty())
            return plan;
    }

    // Confere o zip com o catalogo (sha256 quando a loja informa, senao md5).
    bool verified = true;
    if (package.sha256.size() == 64)
        verified = updater::fileSha256(plan.zip) == package.sha256;
    else if (package.md5.size() == 32)
        verified = fileMd5(plan.zip) == package.md5;
    if (progress)
        progress(95);
    if (!verified)
    {
        sysapp::log("loja: %s com hash diferente do catalogo", package.name.c_str());
        discard(plan);
        plan.error = tr("O arquivo baixado esta corrompido");
        return plan;
    }

    unzFile zip = unzOpen(plan.zip.c_str());
    if (!zip)
    {
        discard(plan);
        plan.error = tr("O arquivo baixado esta corrompido");
        return plan;
    }
    std::string manifestText;
    plan.fromZip = readZipFile(zip, "manifest.install", manifestText) && !manifestText.empty();
    readZipFile(zip, "info.json", plan.infoJson);
    if (plan.fromZip)
        plan.manifest = splitLines(manifestText);
    else
    {
        // Sem manifest: como a libget, todos os arquivos do zip viram "U:".
        int rc = unzGoToFirstFile(zip);
        while (rc == UNZ_OK)
        {
            char name[1024] = {};
            unz_file_info info {};
            if (unzGetCurrentFileInfo(zip, &info, name, sizeof name - 1, nullptr, 0, nullptr, 0) == UNZ_OK)
            {
                std::string path = name;
                if (!path.empty() && path.back() != '/' && path != "info.json" && path != "manifest.install")
                    plan.manifest.push_back("U: " + path);
            }
            rc = unzGoToNextFile(zip);
        }
    }
    unzClose(zip);

    std::vector<Entry> entries = parseManifest(plan.manifest);
    if (entries.empty())
    {
        discard(plan);
        plan.error = tr("Este pacote nao tem arquivos para instalar");
        return plan;
    }
    // Pasta mostrada ao usuario: atmosphere/contents/<id>, senao a pasta de segundo
    // nivel (switch/app, config/app), senao o proprio arquivo (solto na raiz ou em /switch).
    auto placeOf = [](const std::string& path, bool contents) {
        int keep    = contents ? 3 : 2;
        size_t cut  = std::string::npos;
        size_t from = 0;
        for (int i = 0; i < keep; i++)
        {
            cut = path.find('/', from);
            if (cut == std::string::npos)
                break;
            from = cut + 1;
        }
        return "/" + (cut == std::string::npos ? path : path.substr(0, cut));
    };
    std::set<std::string> places;
    std::set<std::string> existing;
    const bool fresh = package.status == Status::Get;
    for (const auto& entry : entries)
    {
        if (const char* reason = blockedReason(entry.path))
        {
            sysapp::log("loja: %s recusado por %s", package.name.c_str(), entry.path.c_str());
            discard(plan);
            plan.error = tr(reason);
            return plan;
        }
        std::string p = lower(entry.path);
        bool contents = p.rfind("atmosphere/contents/", 0) == 0;
        if (contents)
            plan.sysmodule = true;
        // Pacote que a loja nao conhece, mas cujos arquivos ja estao no cartao: foi
        // instalado por fora e vai ser sobrescrito (G e L nao sobrescrevem; ver apply).
        if (fresh && entry.op != 'G' && entry.op != 'L' && exists(ROOT + entry.path))
            existing.insert(placeOf(entry.path, contents));
        if (p.rfind("switch/", 0) == 0)
            continue; // o aviso de sistema lista so o que fica fora de /switch
        plan.outsideSwitch = true;
        places.insert(placeOf(entry.path, contents));
    }
    plan.places.assign(places.begin(), places.end());
    plan.existing.assign(existing.begin(), existing.end());
    if (progress)
        progress(100);
    return plan;
}

void discard(const Plan& plan)
{
    if (!plan.zip.empty())
        ::remove(plan.zip.c_str());
}

std::string apply(const Package& package, const Plan& plan, const std::function<void(int)>& progress)
{
    std::lock_guard<std::mutex> lock(g_storeLock);
    const std::string base         = packageDir(package.name);
    const std::string manifestPath = base + "manifest.install";
    const std::string infoPath     = base + "info.json";

    // Arquivos "U" da versao instalada: os que sumirem na nova sao apagados no fim.
    std::set<std::string> oldUpdate;
    {
        std::string text;
        if (readFile(manifestPath, text))
            for (const auto& entry : parseManifest(splitLines(text)))
                if (entry.op == 'U' && !blockedReason(entry.path))
                    oldUpdate.insert(entry.path);
    }

    unzFile zip = unzOpen(plan.zip.c_str());
    if (!zip)
    {
        discard(plan);
        return tr("O arquivo baixado esta corrompido");
    }
    std::unordered_map<std::string, unz_file_pos> positions;
    for (int rc = unzGoToFirstFile(zip); rc == UNZ_OK; rc = unzGoToNextFile(zip))
    {
        char name[1024] = {};
        unz_file_info info {};
        if (unzGetCurrentFileInfo(zip, &info, name, sizeof name - 1, nullptr, 0, nullptr, 0) != UNZ_OK)
            continue;
        unz_file_pos pos {};
        if (unzGetFilePos(zip, &pos) == UNZ_OK)
            positions[cleanPath(name)] = pos;
    }

    // info.json sai antes e volta por ultimo: se cair no meio, a loja mostra
    // "Atualizar" (manifest sem info.json) e da para repetir.
    ::remove(infoPath.c_str());
    std::string manifestText;
    for (const auto& line : plan.manifest)
        manifestText += line + "\n";
    if (!writeFile(manifestPath, manifestText))
    {
        unzClose(zip);
        discard(plan);
        return tr("Nao foi possivel gravar no cartao SD");
    }

    std::vector<Entry> entries = parseManifest(plan.manifest);
    std::set<std::string> written;
    std::vector<char> buffer(64 * 1024);
    std::string error;
    for (size_t i = 0; i < entries.size() && error.empty(); i++)
    {
        const Entry& entry = entries[i];
        if (progress)
            progress((int)(i * 100 / entries.size()));
        written.insert(entry.path);
        if (entry.op == 'L')
            continue;
        auto it = positions.find(entry.path);
        if (it == positions.end())
        {
            sysapp::log("loja: %s sem %s no zip", package.name.c_str(), entry.path.c_str());
            continue; // como a libget: segue sem esse arquivo
        }
        const std::string dest = ROOT + entry.path;
        if (entry.op == 'G' && exists(dest))
            continue;
        if (unzGoToFilePos(zip, &it->second) != UNZ_OK || unzOpenCurrentFile(zip) != UNZ_OK)
        {
            error = tr("O arquivo baixado esta corrompido");
            break;
        }
        updater::makeParentDirs(dest);
        const std::string part = dest + ".part";
        FILE* out              = fopen(part.c_str(), "wb");
        if (!out)
        {
            unzCloseCurrentFile(zip);
            error = tr("Nao foi possivel gravar no cartao SD");
            break;
        }
        bool ok = true;
        int got;
        while ((got = unzReadCurrentFile(zip, buffer.data(), (unsigned)buffer.size())) > 0)
            if (fwrite(buffer.data(), 1, (size_t)got, out) != (size_t)got)
            {
                ok = false;
                break;
            }
        ok = (fclose(out) == 0) && ok && got >= 0;
        ok = (unzCloseCurrentFile(zip) == UNZ_OK) && ok; // UNZ_CRCERROR se o conteudo veio errado
        if (!ok)
        {
            ::remove(part.c_str());
            error = tr("Nao foi possivel gravar no cartao SD");
            break;
        }
        ::remove(dest.c_str());
        if (rename(part.c_str(), dest.c_str()) != 0)
        {
            ::remove(part.c_str());
            sysapp::log("loja: troca de %s falhou", dest.c_str());
            error = i18n::format(tr("Nao foi possivel substituir %s (feche o app aberto e tente de novo)"),
                entry.path.c_str());
        }
    }
    unzClose(zip);
    discard(plan);
    if (!error.empty())
        return error;

    // Arquivos que a versao antiga tinha e a nova nao tem mais.
    std::set<std::string> gone;
    for (const auto& path : oldUpdate)
        if (!written.count(path))
        {
            ::remove((ROOT + path).c_str());
            gone.insert(path);
        }
    removeEmptyDirs(gone);

    // info.json: o do zip (se houver) com a versao do catalogo, para a loja e o app
    // Homebrew App Store concordarem que esta em dia.
    nlohmann::json info = nlohmann::json::parse(plan.infoJson, nullptr, false);
    if (!info.is_object())
        info = nlohmann::json::object();
    info["version"] = package.version;
    if (!writeFile(infoPath, info.dump()))
        return tr("Nao foi possivel gravar no cartao SD");
    if (progress)
        progress(100);
    sysapp::log("loja: %s %s instalado (%zu arquivos)", package.name.c_str(), package.version.c_str(), entries.size());
    return "";
}

std::string remove(const std::string& name)
{
    std::lock_guard<std::mutex> lock(g_storeLock);
    const std::string base         = packageDir(name);
    const std::string manifestPath = base + "manifest.install";
    std::string text;
    if (!readFile(manifestPath, text))
        return tr("Este app nao foi instalado pela loja");
    std::set<std::string> files;
    for (const auto& entry : parseManifest(splitLines(text)))
    {
        if (blockedReason(entry.path))
            continue;
        files.insert(entry.path);
        if (entry.op != 'E')
            ::remove((ROOT + entry.path).c_str());
    }
    removeEmptyDirs(files);
    ::remove(manifestPath.c_str());
    ::remove((base + "info.json").c_str());
    ::remove((base + "icon.png").c_str());
    rmdir(base.c_str());
    sysapp::log("loja: %s removido", name.c_str());
    return "";
}

// ---------------------------------------------------------------- resumo

namespace
{
std::string summaryText(const std::vector<Package>& packages)
{
    int updates = 0, installed = 0;
    std::string lines;
    for (const auto& p : packages)
    {
        if (p.status == Status::Get)
            continue;
        installed++;
        if (p.status == Status::Update)
            updates++;
        std::string nro;
        if (p.binary.size() > 5 && p.binary[0] == '/' && lower(p.binary.substr(p.binary.size() - 4)) == ".nro")
            nro = "sdmc:" + p.binary;
        auto clean = [](std::string v)
        {
            std::replace(v.begin(), v.end(), '\t', ' ');
            std::replace(v.begin(), v.end(), '\n', ' ');
            return v;
        };
        lines += "P\t" + clean(nro) + "\t" + clean(p.name) + "\t" + clean(p.installedVersion) + "\t" + clean(p.version)
               + "\t" + (p.status == Status::Update ? "U" : "I") + "\n";
    }
    return "catalog=" + std::to_string(packages.size()) + "\nupdates=" + std::to_string(updates)
         + "\ninstalled=" + std::to_string(installed) + "\n" + lines;
}

void writeSummaryLocked(const std::vector<Package>& packages)
{
    std::string text = summaryText(packages);
    std::string old;
    if (readFile(summaryPath(), old) && old == text)
        return;
    writeFile(summaryPath(), text);
}
} // namespace

void writeSummary(const std::vector<Package>& packages)
{
    std::lock_guard<std::mutex> lock(g_storeLock);
    writeSummaryLocked(packages);
}

Summary readSummary()
{
    Summary summary;
    std::string text;
    if (!readFile(summaryPath(), text))
        return summary;
    summary.ok = true;
    for (const auto& line : splitLines(text))
    {
        if (line.rfind("P\t", 0) == 0)
        {
            std::vector<std::string> parts;
            size_t pos = 2;
            for (;;)
            {
                size_t next = line.find('\t', pos);
                parts.push_back(line.substr(pos, next == std::string::npos ? std::string::npos : next - pos));
                if (next == std::string::npos)
                    break;
                pos = next + 1;
            }
            if (parts.size() >= 4)
            {
                Installed item { parts[0], parts[1], parts[2], parts[3] };
                item.update = parts.size() >= 5 ? parts[4] == "U" : parts[2] != parts[3];
                summary.packages.push_back(item);
            }
        }
        else if (line.rfind("catalog=", 0) == 0)
            summary.catalog = std::atoi(line.c_str() + 8);
        else if (line.rfind("updates=", 0) == 0)
            summary.updates = std::atoi(line.c_str() + 8);
        else if (line.rfind("installed=", 0) == 0)
            summary.installed = std::atoi(line.c_str() + 10);
    }
    summary.time = readRepoTime();
    return summary;
}

bool backgroundRefresh(bool network)
{
    std::lock_guard<std::mutex> lock(g_storeLock);
    std::time_t now  = std::time(nullptr);
    std::time_t when = readRepoTime();
    bool cached      = exists(repoPath());
    // Catalogo novo muda a data mostrada na HOME mesmo com o resumo igual.
    bool fetched = false;
    if (network && (!cached || when <= 0 || now - when > CACHE_AGE || when > now + 3600))
    {
        std::string error = downloadCatalog();
        if (!error.empty())
            sysapp::log("loja: atualizacao em segundo plano falhou: %s", error.c_str());
        fetched = error.empty();
    }
    if (!exists(repoPath()))
        return false;
    std::vector<Package> packages;
    if (!parseCatalog(repoPath(), packages, false))
        return fetched;
    refreshStatus(packages);
    std::string text = summaryText(packages);
    std::string old;
    if (readFile(summaryPath(), old) && old == text)
        return fetched;
    return writeFile(summaryPath(), text) || fetched;
}
} // namespace store
