#include "updater.hpp"
#include "safe_mode.hpp"
#include "i18n.hpp"
#include "system_applet.hpp"

#include <curl/curl.h>
#include <sys/stat.h>

#include <algorithm>
#include <borealis/extern/nlohmann/json.hpp>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <mutex>
#include <utility>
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

// O HOME original (qlaunch) pede a conexao ao nifm antes de usar a internet.
// Sem um pedido aceito, o Wi-Fi aparece conectado mas o connect() de saida
// falha ("Couldn't connect to server"). Este objeto mantem o pedido aberto
// enquanto durar a consulta/download.
// So o updater usa a rede no processo da HOME; uma consulta/instalacao por vez,
// porque o NetRequest reabre os sockets.
std::mutex g_netLock;

class NetRequest
{
  public:
    NetRequest() : guard(g_netLock)
    {
#ifdef __SWITCH__
        Result rc = nifmInitialize(NifmServiceType_System);
        if (R_FAILED(rc))
            rc = nifmInitialize(NifmServiceType_User);
        sysapp::log("rede: nifm rc=0x%x", rc);
        if (R_FAILED(rc))
            return;
        inited = true;
        rc = nifmCreateRequest(&request, true);
        if (R_FAILED(rc))
        {
            sysapp::log("rede: CreateRequest rc=0x%x", rc);
            return;
        }
        created = true;
        rc = nifmRequestSubmit(&request);
        if (R_FAILED(rc))
        {
            sysapp::log("rede: RequestSubmit rc=0x%x", rc);
            return;
        }
        // Espera ate 15 s o nifm aceitar (Available) ou recusar.
        NifmRequestState state = NifmRequestState_Invalid;
        int waited             = 0;
        for (; waited < 150; waited++)
        {
            if (R_FAILED(nifmGetRequestState(&request, &state)))
                break;
            if (state == NifmRequestState_Available)
            {
                ok = true;
                break;
            }
            if (state != NifmRequestState_OnHold)
                break;
            svcSleepThread(100'000'000ULL);
        }
        sysapp::log("rede: pedido estado=%d apos %d x100ms", (int)state, waited);
        if (!ok)
            return;

        // Os sockets da HOME abrem no boot (borealis), antes de existir um pedido
        // aceito, e o connect() sai com "Couldn't connect to server". O teste que
        // funcionou (ota-probe) abria os sockets depois do pedido: faz o mesmo aqui.
        socketExit();
        socketsReopened = true;
        rc = socketInitializeDefault();
        sysapp::log("rede: sockets reabertos rc=0x%x", rc);
        if (R_FAILED(rc))
            ok = false;
#else
        ok = true;
#endif
    }
    ~NetRequest()
    {
#ifdef __SWITCH__
        if (socketsReopened)
        {
            // Volta a configuracao enxuta que o borealis usa fora de Application.
            socketExit();
            SocketInitConfig cfg = *socketGetDefaultInitConfig();
            cfg.num_bsd_sessions = 2;
            cfg.sb_efficiency    = 1;
            Result rc = socketInitialize(&cfg);
            if (R_FAILED(rc))
            {
                // Sem sockets o proximo OTA/rede quebra; tenta a configuracao padrao.
                sysapp::log("rede: sockets enxutos falharam rc=0x%x", rc);
                rc = socketInitializeDefault();
                if (R_FAILED(rc))
                    sysapp::log("rede: sockets padrao falharam rc=0x%x", rc);
            }
        }
        if (created)
        {
            nifmRequestCancel(&request);
            nifmRequestClose(&request);
        }
        if (inited)
            nifmExit();
#endif
    }
    bool ok = false;

  private:
    std::lock_guard<std::mutex> guard;
#ifdef __SWITCH__
    NifmRequest request = {};
#endif
    bool inited          = false;
    bool created         = false;
    bool socketsReopened = false;
};

std::string curlError(CURLcode rc, const char* detail)
{
    if (detail && detail[0])
        return detail;
    return curl_easy_strerror(rc);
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
    const std::atomic<bool>* cancel = nullptr; // true: o curl para o download
};

int onProgress(void* user, curl_off_t total, curl_off_t now, curl_off_t, curl_off_t)
{
    auto* state = static_cast<ProgressState*>(user);
    if (state->cancel && state->cancel->load())
        return 1; // CURLE_ABORTED_BY_CALLBACK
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

long long fileSize(const std::string& path)
{
    struct stat st;
    if (stat(path.c_str(), &st) != 0)
        return -1;
    return (long long)st.st_size;
}

// Confere tamanho e sha256 com o que o GitHub informou para o asset.
bool matchesAsset(const std::string& path, long long size, const std::string& sha256)
{
    long long actual = fileSize(path);
    if (size > 0 && actual != size)
    {
        sysapp::log("ota: %s tamanho %lld != %lld", path.c_str(), actual, size);
        return false;
    }
#ifdef __SWITCH__
    if (sha256.size() == 64)
    {
        FILE* file = fopen(path.c_str(), "rb");
        if (!file)
            return false;
        Sha256Context ctx;
        sha256ContextCreate(&ctx);
        std::vector<char> buffer(256 * 1024);
        size_t n;
        while ((n = fread(buffer.data(), 1, buffer.size(), file)) > 0)
            sha256ContextUpdate(&ctx, buffer.data(), n);
        bool readOk = !ferror(file);
        fclose(file);
        if (!readOk)
            return false;
        uint8_t hash[SHA256_HASH_SIZE];
        sha256ContextGetHash(&ctx, hash);
        char hex[SHA256_HASH_SIZE * 2 + 1];
        for (int i = 0; i < SHA256_HASH_SIZE; i++)
            snprintf(hex + i * 2, 3, "%02x", hash[i]);
        if (sha256 != hex)
        {
            sysapp::log("ota: %s sha256 diferente", path.c_str());
            return false;
        }
    }
#endif
    return true;
}

// Troca segura: o atual vira .bak por rename e o novo entra no lugar.
// Se o rename do novo falhar, o .bak volta. hadOld diz se existia arquivo antes.
bool swapIn(const std::string& fresh, const std::string& path, const std::string& bak, bool& hadOld)
{
    hadOld = exists(path);
    // O .bak antigo so e apagado depois que o novo entrou: se algo falhar no meio,
    // ele volta e o modo de seguranca continua com a copia para voltar atras.
    const std::string oldBak = bak + ".old";
    bool hadBak              = false;
    if (hadOld)
    {
        remove(oldBak.c_str());
        hadBak = exists(bak) && rename(bak.c_str(), oldBak.c_str()) == 0;
        if (rename(path.c_str(), bak.c_str()) != 0)
        {
            if (hadBak)
                rename(oldBak.c_str(), bak.c_str());
            return false;
        }
    }
    if (rename(fresh.c_str(), path.c_str()) == 0)
    {
        if (hadBak)
            remove(oldBak.c_str());
        return true;
    }
    if (hadOld)
    {
        rename(bak.c_str(), path.c_str());
        if (hadBak)
            rename(oldBak.c_str(), bak.c_str());
    }
    return false;
}

// Desfaz swapIn: tira o novo e devolve o .bak ao lugar.
void swapBack(const std::string& path, const std::string& bak, bool hadOld)
{
    if (!hadOld)
    {
        remove(path.c_str());
        return;
    }
    if (!exists(bak))
        return; // nada para devolver: melhor manter o novo do que ficar sem nenhum
    remove(path.c_str());
    if (rename(bak.c_str(), path.c_str()) != 0)
        copyFile(bak, path);
}

std::atomic<bool> g_romfsSwapping{false};

bool validRomfs(const std::string& path); // definida mais abaixo

#ifdef __SWITCH__
// Solta o romfs da HOME (romfs.bin aberto) e monta de novo no fim do escopo,
// inclusive em qualquer return de erro. Depois de uma troca bem-sucedida monta
// o romfs.bin.bak, que e o par do exefs ainda em execucao; o romfs.bin novo so
// entra no proximo boot, junto com o exefs novo.
struct RomfsRelease
{
    bool mounted   = false;
    bool installed = false;
    std::string bak;
    explicit RomfsRelease(std::string bakPath) : bak(std::move(bakPath))
    {
        if (envIsNso())
        {
            g_romfsSwapping = true;
            romfsExit();
            mounted = true;
        }
    }
    ~RomfsRelease()
    {
        if (!mounted)
            return;
        bool ok = false;
        if (installed && exists(bak) && validRomfs(bak))
            ok = R_SUCCEEDED(romfsMountFromFsdev(bak.c_str(), 0, "romfs"));
        if (!ok)
            ok = mountInstalledRomfs();
        if (!ok)
            sysapp::log("ota: romfs nao remontou");
        g_romfsSwapping = false;
    }
};
#endif

std::string download(const std::string& url, const std::string& path, ProgressState& state)
{
    FILE* file = fopen(path.c_str(), "wb");
    if (!file)
        return tr("Nao foi possivel gravar no cartao SD");

    CURL* curl = curl_easy_init();
    if (!curl)
    {
        fclose(file);
        remove(path.c_str());
        return tr("Falha ao iniciar a rede");
    }

    char detail[CURL_ERROR_SIZE] = {};
    std::string agent            = userAgent();
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.c_str());
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, detail);
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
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
    if (rc == CURLE_ABORTED_BY_CALLBACK)
        return tr(CANCELED);
    if (rc != CURLE_OK)
        return i18n::format(tr("Download falhou (%s)"), curlError(rc, detail).c_str());
    if (status != 200)
        return i18n::format(tr("Download falhou (HTTP %ld)"), status);
    return tr("Falha ao gravar no cartao SD");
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

// .nro: "NRO0" no offset 0x10.
bool validNro(const std::string& path)
{
    char head[0x14] = {};
    long size       = 0;
    return readHeader(path, head, sizeof head, size) && std::memcmp(head + 0x10, "NRO0", 4) == 0
        && size > 64 * 1024;
}

// GET /repos/<repo>/releases/latest. Retorna "" e preenche json, ou a mensagem de erro.
// Precisa de um NetRequest aberto por quem chama.
std::string latestReleaseJson(const std::string& repo, nlohmann::json& json)
{
    CURL* curl = curl_easy_init();
    if (!curl)
        return tr("Falha ao iniciar a rede");

    std::string url = "https://api.github.com/repos/" + repo + "/releases/latest";
    std::string body;
    struct curl_slist* headers = nullptr;
    headers = curl_slist_append(headers, "Accept: application/vnd.github+json");
    std::string agent = userAgent();
    char detail[CURL_ERROR_SIZE] = {};

    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, detail);
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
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
    if (rc == CURLE_OK)
        sysapp::log("ota: %s HTTP %ld, %zu bytes", repo.c_str(), status, body.size());

    if (rc != CURLE_OK)
    {
        std::string error = i18n::format(tr("Sem conexao com o GitHub (%s)"), curlError(rc, detail).c_str());
        sysapp::log("ota: curl rc=%d %s", (int)rc, error.c_str());
        return error;
    }
    if (status == 404)
        return tr("Nenhuma versao publicada ainda");
    if (status != 200)
        return i18n::format(tr("GitHub respondeu %ld"), status);

    json = nlohmann::json::parse(body, nullptr, false);
    if (json.is_discarded() || !json.contains("tag_name") || !json["tag_name"].is_string())
        return tr("Resposta invalida do GitHub");
    return "";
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
    NetRequest net;
    if (!net.ok)
    {
        release.error = tr("Sem internet: conecte o Wi-Fi e tente de novo");
        return release;
    }
    nlohmann::json json;
    release.error = latestReleaseJson(REPO, json);
    if (!release.error.empty())
        return release;

    release.version = json["tag_name"].get<std::string>();
    if (!release.version.empty() && (release.version[0] == 'v' || release.version[0] == 'V'))
        release.version.erase(0, 1);

    if (json.contains("assets") && json["assets"].is_array())
    {
        for (auto& asset : json["assets"])
        {
            if (!asset.is_object())
                continue;
            std::string name = asset.value("name", "");
            std::string url  = asset.value("browser_download_url", "");
            long long size   = (asset.contains("size") && asset["size"].is_number_integer())
                                   ? asset["size"].get<long long>() : -1;
            std::string sha;
            if (asset.contains("digest") && asset["digest"].is_string())
            {
                std::string digest = asset["digest"].get<std::string>();
                if (digest.rfind("sha256:", 0) == 0 && digest.size() == 7 + 64)
                    sha = digest.substr(7);
            }
            if (name == EXEFS_ASSET)
            {
                release.exefsUrl    = url;
                release.exefsSize   = size;
                release.exefsSha256 = sha;
            }
            else if (name == ROMFS_ASSET)
            {
                release.romfsUrl    = url;
                release.romfsSize   = size;
                release.romfsSha256 = sha;
            }
        }
    }
    if (release.exefsUrl.empty() || release.romfsUrl.empty())
    {
        release.error = i18n::format(tr("A versao %s esta incompleta no GitHub"), release.version.c_str());
        return release;
    }

    release.ok = true;
    return release;
}

std::string install(const Release& release, const std::function<void(int)>& progress)
{
    initCurl();
    NetRequest net;
    if (!net.ok)
        return tr("Sem internet: conecte o Wi-Fi e tente de novo");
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

    // 2) Confere tamanho/sha256 do GitHub e os formatos.
    if (!matchesAsset(romfsTemp, release.romfsSize, release.romfsSha256)
        || !matchesAsset(exefsTemp, release.exefsSize, release.exefsSha256)
        || !validRomfs(romfsTemp) || !validExefs(exefsTemp))
    {
        remove(romfsTemp.c_str());
        remove(exefsTemp.c_str());
        return tr("Os arquivos baixados estao corrompidos");
    }

    // 3) Troca os dois. Os atuais viram .bak (exefs.nsp.bak / romfs.bin.bak) e
    //    ficam como copia para voltar atras. Se qualquer passo falhar, os dois
    //    voltam juntos, para nao misturar programa novo com recursos velhos.
    const std::string exefsBak = std::string(EXEFS_PATH) + ".bak";
    const std::string romfsBak = std::string(ROMFS_PATH) + ".bak";
    {
#ifdef __SWITCH__
        RomfsRelease romfs(romfsBak); // romfs.bin em uso esta aberto; remonta ao sair do bloco
#endif
        bool hadRomfs = false, hadExefs = false;
        if (!swapIn(romfsTemp, ROMFS_PATH, romfsBak, hadRomfs))
        {
            remove(romfsTemp.c_str());
            remove(exefsTemp.c_str());
            sysapp::log("ota: troca do romfs falhou");
            return tr("Nao foi possivel substituir romfs.bin");
        }
        if (!swapIn(exefsTemp, EXEFS_PATH, exefsBak, hadExefs))
        {
            remove(exefsTemp.c_str());
            swapBack(ROMFS_PATH, romfsBak, hadRomfs);
            sysapp::log("ota: troca do exefs falhou, romfs desfeito");
            return tr("Nao foi possivel substituir exefs.nsp");
        }
#ifdef __SWITCH__
        romfs.installed = hadRomfs; // segue com o romfs antigo (.bak) ate o reboot
#endif
    }
    sysapp::log("ota: instalado %s", release.version.c_str());
    return "";
}

bool romfsSwapping()
{
    return g_romfsSwapping;
}

// recover/mount rodam antes do sysapp::init (o sysapp::log ainda nao grava):
// a mensagem vai tambem para o boot-trace.log.
static void bootLog(const char* text)
{
    sysapp::log("%s", text);
    safemode::bootTrace(text);
}

void recoverInterruptedInstall()
{
    const std::string exefsPart = std::string(EXEFS_PATH) + ".part";
    const std::string romfsPart = std::string(ROMFS_PATH) + ".part";
    const std::string romfsBak  = std::string(ROMFS_PATH) + ".bak";
    const std::string romfsNew  = std::string(ROMFS_PATH) + ".new";
    // Queda dentro da troca do romfs: romfs.bin ja virou .bak e o novo nao entrou.
    if (!exists(ROMFS_PATH) && exists(romfsBak) && validRomfs(romfsBak))
    {
        if (rename(romfsBak.c_str(), ROMFS_PATH) != 0)
            copyFile(romfsBak, ROMFS_PATH);
        bootLog("ota: romfs.bin ausente, .bak devolvido");
    }
    if (exists(exefsPart))
    {
        // Os dois .part existem: o OTA caiu antes de trocar qualquer coisa.
        // So o exefs.part: o romfs ja foi trocado e o exefs nao -> desfaz o romfs.
        if (!exists(romfsPart) && exists(romfsBak) && validRomfs(romfsBak))
        {
            remove(ROMFS_PATH);
            if (rename(romfsBak.c_str(), ROMFS_PATH) != 0)
                copyFile(romfsBak, ROMFS_PATH);
            bootLog("ota: instalacao interrompida, romfs antigo devolvido");
        }
        remove(exefsPart.c_str());
        remove(romfsPart.c_str());
    }
    // Instalacao pelo PC/FTP: com a HOME rodando o romfs.bin fica aberto e nao da para
    // trocar; quem instala deixa romfs.bin.new e ele entra aqui, antes de montar (e
    // depois da recuperacao do OTA, que nao pode desfazer esta troca). O atual vira
    // .bak (par do exefs.nsp.bak, para o modo de seguranca).
    if (exists(romfsNew))
    {
        bool hadOld = false;
        if (!validRomfs(romfsNew))
        {
            remove(romfsNew.c_str());
            bootLog("ftp: romfs.bin.new invalido, apagado");
        }
        else if (swapIn(romfsNew, ROMFS_PATH, romfsBak, hadOld))
            bootLog("ftp: romfs.bin.new instalado");
        else
        {
            remove(romfsNew.c_str()); // nao tenta de novo a cada boot
            bootLog("ftp: troca do romfs.bin.new falhou, apagado");
        }
    }
}

bool mountInstalledRomfs()
{
#ifdef __SWITCH__
    const std::string bak = std::string(ROMFS_PATH) + ".bak";
    if (exists(ROMFS_PATH) && validRomfs(ROMFS_PATH)
        && R_SUCCEEDED(romfsMountFromFsdev(ROMFS_PATH, 0, "romfs")))
        return true;
    if (exists(bak) && validRomfs(bak) && R_SUCCEEDED(romfsMountFromFsdev(bak.c_str(), 0, "romfs")))
    {
        sysapp::log("romfs: usando %s", bak.c_str());
        safemode::bootTrace("romfs: usando romfs.bin.bak");
        return true;
    }
    return false;
#else
    return true;
#endif
}

std::string installNroAsset(const std::string& repo, const std::string& assetName, const std::string& path,
    const std::function<void(int)>& progress, const std::atomic<bool>* cancel)
{
    initCurl();
    NetRequest net;
    if (!net.ok)
        return tr("Sem internet: conecte o Wi-Fi e tente de novo");

    nlohmann::json json;
    std::string error = latestReleaseJson(repo, json);
    if (!error.empty())
        return error;

    std::string url, sha;
    long long size = -1;
    if (json.contains("assets") && json["assets"].is_array())
    {
        for (auto& asset : json["assets"])
        {
            if (!asset.is_object() || asset.value("name", "") != assetName)
                continue;
            url  = asset.value("browser_download_url", "");
            size = (asset.contains("size") && asset["size"].is_number_integer()) ? asset["size"].get<long long>() : -1;
            if (asset.contains("digest") && asset["digest"].is_string())
            {
                std::string digest = asset["digest"].get<std::string>();
                if (digest.rfind("sha256:", 0) == 0 && digest.size() == 7 + 64)
                    sha = digest.substr(7);
            }
            break;
        }
    }
    if (url.empty())
        return i18n::format(tr("A ultima versao no GitHub nao tem o %s"), assetName.c_str());
    if (cancel && cancel->load())
        return tr(CANCELED);

    makeParents(path);
    const std::string part = path + ".part";
    ProgressState state;
    state.callback = &progress;
    state.cancel   = cancel;
    error          = download(url, part, state);
    if (!error.empty())
        return error;
    if (!matchesAsset(part, size, sha) || !validNro(part))
    {
        remove(part.c_str());
        return tr("O arquivo baixado esta corrompido");
    }
    // Ninguem roda este .nro agora (ele nao existia ou e reinstalacao): troca direto.
    remove(path.c_str());
    if (rename(part.c_str(), path.c_str()) != 0)
    {
        remove(part.c_str());
        return tr("Falha ao gravar no cartao SD");
    }
    sysapp::log("ota: %s instalado em %s", assetName.c_str(), path.c_str());
    return "";
}

// ---------------------------------------------------------------- rede da loja

struct NetSession::Impl
{
    NetRequest request;
};

NetSession::NetSession()
{
    initCurl();
    impl = new Impl();
}

NetSession::~NetSession()
{
    delete impl;
}

bool NetSession::ok() const
{
    return impl && impl->request.ok;
}

namespace
{
struct LimitedBody
{
    std::string* body;
    size_t max;
    bool overflow = false;
};

size_t writeLimited(char* data, size_t size, size_t count, void* user)
{
    auto* state  = static_cast<LimitedBody*>(user);
    size_t bytes = size * count;
    if (state->max && state->body->size() + bytes > state->max)
    {
        state->overflow = true;
        return 0; // o curl para com CURLE_WRITE_ERROR
    }
    state->body->append(data, bytes);
    return bytes;
}
} // namespace

std::string fetchToMemory(const std::string& url, std::string& body, long timeoutSeconds, size_t maxBytes)
{
    body.clear();
    CURL* curl = curl_easy_init();
    if (!curl)
        return tr("Falha ao iniciar a rede");
    LimitedBody state { &body, maxBytes };
    char detail[CURL_ERROR_SIZE] = {};
    std::string agent            = userAgent();
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_USERAGENT, agent.c_str());
    curl_easy_setopt(curl, CURLOPT_ERRORBUFFER, detail);
    curl_easy_setopt(curl, CURLOPT_IPRESOLVE, CURL_IPRESOLVE_V4);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_CONNECTTIMEOUT, 10L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, timeoutSeconds);
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, writeLimited);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &state);
    CURLcode rc = curl_easy_perform(curl);
    long status = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &status);
    curl_easy_cleanup(curl);
    if (state.overflow)
    {
        body.clear();
        return tr("Resposta grande demais");
    }
    if (rc != CURLE_OK)
    {
        body.clear();
        return i18n::format(tr("Download falhou (%s)"), curlError(rc, detail).c_str());
    }
    if (status != 200)
    {
        body.clear();
        return i18n::format(tr("Download falhou (HTTP %ld)"), status);
    }
    return "";
}

std::string downloadFile(const std::string& url, const std::string& path, const std::function<void(int)>& progress,
    const std::atomic<bool>* cancel, int base, int span)
{
    makeParents(path);
    ProgressState state;
    state.callback = &progress;
    state.base     = base;
    state.span     = span;
    state.cancel   = cancel;
    return download(url, path, state);
}

std::string fileSha256(const std::string& path)
{
#ifdef __SWITCH__
    FILE* file = fopen(path.c_str(), "rb");
    if (!file)
        return "";
    Sha256Context ctx;
    sha256ContextCreate(&ctx);
    std::vector<char> buffer(64 * 1024);
    size_t n;
    while ((n = fread(buffer.data(), 1, buffer.size(), file)) > 0)
        sha256ContextUpdate(&ctx, buffer.data(), n);
    bool readOk = !ferror(file);
    fclose(file);
    if (!readOk)
        return "";
    uint8_t hash[SHA256_HASH_SIZE];
    sha256ContextGetHash(&ctx, hash);
    char hex[SHA256_HASH_SIZE * 2 + 1];
    for (int i = 0; i < SHA256_HASH_SIZE; i++)
        snprintf(hex + i * 2, 3, "%02x", hash[i]);
    return hex;
#else
    return "";
#endif
}

void makeParentDirs(const std::string& path)
{
    makeParents(path);
}

} // namespace updater
