#include "updater.hpp"

#include <curl/curl.h>
#include <sys/stat.h>

#include <algorithm>
#include <borealis/extern/nlohmann/json.hpp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <vector>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace updater
{

namespace
{

void initCurl()
{
    static std::once_flag once;
    std::call_once(once, [] { curl_global_init(CURL_GLOBAL_DEFAULT); });
}

std::string userAgent()
{
    return std::string("switch-home/") + currentVersion();
}

size_t writeString(char* data, size_t size, size_t count, void* user)
{
    static_cast<std::string*>(user)->append(data, size * count);
    return size * count;
}

size_t writeFile(char* data, size_t size, size_t count, void* user)
{
    return fwrite(data, size, count, static_cast<FILE*>(user)) * size;
}

struct ProgressState
{
    const std::function<void(int)>* callback = nullptr;
    int base  = 0;   // faixa da barra que este download ocupa
    int span  = 100;
    int last  = -1;
};

int onProgress(void* user, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t)
{
    auto* state = static_cast<ProgressState*>(user);
    if (total <= 0 || !state->callback || !*state->callback)
        return 0;
    int percent = state->base + (int)(now * state->span / total);
    if (percent != state->last)
    {
        state->last = percent;
        (*state->callback)(percent);
    }
    return 0;
}

bool exists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

void makeParents(const std::string& path)
{
    for (size_t i = path.find('/', 6); i != std::string::npos; i = path.find('/', i + 1))
        mkdir(path.substr(0, i).c_str(), 0777);
}

bool copyFile(const std::string& from, const std::string& to)
{
    FILE* in = fopen(from.c_str(), "rb");
    if (!in)
        return false;
    FILE* out = fopen(to.c_str(), "wb");
    if (!out)
    {
        fclose(in);
        return false;
    }
    std::vector<char> buffer(256 * 1024);
    bool ok = true;
    size_t n;
    while ((n = fread(buffer.data(), 1, buffer.size(), in)) > 0)
    {
        if (fwrite(buffer.data(), 1, n, out) != n)
        {
            ok = false;
            break;
        }
    }
    fclose(in);
    ok = (fclose(out) == 0) && ok;
    return ok;
}

bool replaceWith(const std::string& fresh, const std::string& path)
{
    if (exists(path) && remove(path.c_str()) != 0)
        return false;
    return rename(fresh.c_str(), path.c_str()) == 0;
}

std::string download(const std::string& url, const std::string& path, ProgressState& state)
{
    FILE* file = fopen(path.c_str(), "wb");
    if (!file)
        return "Nao foi possivel gravar no cartao SD";

    CURL* curl = curl_easy_init();
    if (!curl)
    {
        fclose(file);
        remove(path.c_str());
        return "Falha ao iniciar a rede";
    }

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, userAgent().c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_LIMIT, 1024L);
    curl_easy_setopt(curl, CURLOPT_LOW_SPEED_TIME, 30L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeFile);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, file);
    curl_easy_setopt(curl, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(curl, CURLOPT_XFERINFOFUNCTION, onProgress);
    curl_easy_setopt(curl, CURLOPT_XFERINFODATA, &state);

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    bool closed = fclose(file) == 0;

    if (rc == CURLE_OK && status == 200 && closed)
        return "";
    remove(path.c_str());
    if (rc != CURLE_OK)
        return std::string("Download falhou (") + curl_easy_strerror(rc) + ")";
    if (status != 200)
        return "Download falhou (HTTP " + std::to_string(status) + ")";
    return "Falha ao gravar no cartao SD";
}

// Le os primeiros bytes para conferir o formato antes de trocar o HOME.
bool readHeader(const std::string& path, void* out, size_t size, long& fileSize)
{
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return false;
    bool ok = fread(out, 1, size, file) == size;
    fseek(file, 0, SEEK_END);
    fileSize = ftell(file);
    fclose(file);
    return ok;
}

// exefs.nsp e um PFS0 que precisa ter "main" e "main.npdm".
bool validExefs(const std::string& path)
{
    std::vector<char> head(4096);
    long size = 0;
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return false;
    size_t got = fread(head.data(), 1, head.size(), file);
    fseek(file, 0, SEEK_END);
    size = ftell(file);
    fclose(file);
    if (got < 16 || std::memcmp(head.data(), "PFS0", 4) != 0 || size < 64 * 1024)
        return false;
    uint32_t count = 0, tableSize = 0;
    std::memcpy(&count, head.data() + 4, 4);
    std::memcpy(&tableSize, head.data() + 8, 4);
    size_t names = 16 + (size_t)count * 24;
    if (count == 0 || count > 16 || names + tableSize > got)
        return false;
    std::string table(head.data() + names, tableSize);
    return table.find(std::string("main\0", 5)) != std::string::npos
        && table.find("main.npdm") != std::string::npos;
}

// romfs: cabecalho comeca com o tamanho do proprio cabecalho (0x50).
bool validRomfs(const std::string& path)
{
    uint64_t headerSize = 0;
    long size           = 0;
    return readHeader(path, &headerSize, sizeof headerSize, size) && headerSize == 0x50 && size > 64 * 1024;
}

} // namespace

bool isNewer(const std::string& a, const std::string& b)
{
    auto parse = [](const std::string& text) {
        std::vector<long> parts;
        long value  = 0;
        bool digits = false;
        for (char c : text)
        {
            if (c >= '0' && c <= '9')
            {
                value  = value * 10 + (c - '0');
                digits = true;
            }
            else if (c == '.')
            {
                parts.push_back(value);
                value  = 0;
                digits = false;
            }
            else if (c == '-' || c == '+')
                break; // ignora sufixos (ex.: -beta)
        }
        if (digits || !parts.empty())
            parts.push_back(value);
        return parts;
    };
    std::vector<long> x = parse(a), y = parse(b);
    size_t n = std::max(x.size(), y.size());
    x.resize(n, 0);
    y.resize(n, 0);
    for (size_t i = 0; i < n; i++)
        if (x[i] != y[i])
            return x[i] > y[i];
    return false;
}

Release fetchLatest()
{
    Release release;
    initCurl();
    CURL* curl = curl_easy_init();
    if (!curl)
    {
        release.error = "Falha ao iniciar a rede";
        return release;
    }

    std::string url = std::string("https://api.github.com/repos/") + REPO + "/releases/latest";
    std::string body;
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
    std::string agent = userAgent();

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_HTTPHEADER, headers);
    curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.c_str());
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeString);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &body);

    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_slist_free_all(headers);
    curl_easy_cleanup(curl);

    if (rc != CURLE_OK)
    {
        release.error = std::string("Sem conexao com o GitHub (") + curl_easy_strerror(rc) + ")";
        return release;
    }
    if (status == 404)
    {
        release.error = "Nenhuma versao publicada ainda";
        return release;
    }
    if (status != 200)
    {
        release.error = "GitHub respondeu " + std::to_string(status);
        return release;
    }

    nlohmann::json json = nlohmann::json::parse(body, nullptr, false);
    if (json.is_discarded() || !json.contains("tag_name") || !json["tag_name"].is_string())
    {
        release.error = "Resposta invalida do GitHub";
        return release;
    }

    release.version = json["tag_name"].get<std::string>();
    if (!release.version.empty() && (release.version[0] == 'v' || release.version[0] == 'V'))
        release.version.erase(0, 1);

    if (json.contains("assets") && json["assets"].is_array())
    {
        for (auto& asset : json["assets"])
        {
            std::string name = asset.value("name", "");
            if (name == EXEFS_ASSET)
                release.exefsUrl = asset.value("browser_download_url", "");
            else if (name == ROMFS_ASSET)
                release.romfsUrl = asset.value("browser_download_url", "");
        }
    }
    if (release.exefsUrl.empty() || release.romfsUrl.empty())
    {
        release.error = "A versao " + release.version + " esta incompleta no GitHub";
        return release;
    }

    release.ok = true;
    return release;
}

std::string install(const Release& release, const std::function<void(int)>& progress)
{
    initCurl();
    makeParents(EXEFS_PATH);
    makeParents(ROMFS_PATH);

    const std::string exefsTemp = std::string(EXEFS_PATH) + ".part";
    const std::string romfsTemp = std::string(ROMFS_PATH) + ".part";

    // 1) Baixa tudo antes de mexer no que esta instalado.
    ProgressState romfsState;
    romfsState.callback = &progress;
    romfsState.base     = 0;
    romfsState.span     = 90;
    std::string error = download(release.romfsUrl, romfsTemp, romfsState);
    if (!error.empty())
        return error;

    ProgressState exefsState;
    exefsState.callback = &progress;
    exefsState.base     = 90;
    exefsState.span     = 10;
    error = download(release.exefsUrl, exefsTemp, exefsState);
    if (!error.empty())
    {
        remove(romfsTemp.c_str());
        return error;
    }

    // 2) Confere os formatos.
    if (!validRomfs(romfsTemp) || !validExefs(exefsTemp))
    {
        remove(romfsTemp.c_str());
        remove(exefsTemp.c_str());
        return "Os arquivos baixados estao corrompidos";
    }

    // 3) Guarda o HOME atual em exefs.nsp.bak (para voltar apagando o novo e renomeando).
    const std::string backup = std::string(EXEFS_PATH) + ".bak";
    if (exists(EXEFS_PATH))
    {
        remove(backup.c_str());
        if (!copyFile(EXEFS_PATH, backup))
        {
            remove(romfsTemp.c_str());
            remove(exefsTemp.c_str());
            return "Nao foi possivel guardar a copia do HOME atual";
        }
    }

    // 4) Troca os recursos. O romfs.bin em uso esta montado; solta antes
    //    (o HOME e reiniciado logo depois da atualizacao).
#ifdef __SWITCH__
    romfsExit();
#endif
    if (!replaceWith(romfsTemp, ROMFS_PATH))
    {
        remove(romfsTemp.c_str());
        remove(exefsTemp.c_str());
        return "Nao foi possivel substituir romfs.bin";
    }

    // 5) Troca o programa do HOME.
    if (!replaceWith(exefsTemp, EXEFS_PATH))
    {
        remove(exefsTemp.c_str());
        if (exists(backup))
            copyFile(backup, EXEFS_PATH);
        return "Nao foi possivel substituir exefs.nsp";
    }
    return "";
}

} // namespace updater
