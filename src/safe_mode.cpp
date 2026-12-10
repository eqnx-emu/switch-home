#include "safe_mode.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <chrono>
#include <string>
#include <sys/stat.h>

#include <switch.h>

#include "updater.hpp"

namespace safemode
{
namespace
{

struct State
{
    int fails = 0;
    std::string stable;      // ultima versao que ficou de pe
    std::string rolledFrom;  // versao trocada pela anterior no ultimo rollback
};

bool exists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0;
}

std::string trim(std::string text)
{
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
        text.pop_back();
    return text;
}

State load()
{
    State state;
    FILE* file = std::fopen(STATE_PATH, "r");
    if (!file)
        return state;
    char line[128];
    while (std::fgets(line, sizeof line, file))
    {
        std::string text = trim(line);
        size_t eq        = text.find('=');
        if (eq == std::string::npos)
            continue;
        std::string key = text.substr(0, eq), value = text.substr(eq + 1);
        if (key == "fails")
            state.fails = std::atoi(value.c_str());
        else if (key == "stable")
            state.stable = value;
        else if (key == "rolled_from")
            state.rolledFrom = value;
    }
    std::fclose(file);
    if (state.fails < 0 || state.fails > 100)
        state.fails = 0;
    return state;
}

// Arquivo pequeno e reescrito inteiro: se o boot cair no meio, o pior caso e
// perder a conta (volta a 0), nunca ligar o modo de seguranca por engano.
bool save(const State& state)
{
    mkdir("sdmc:/switch", 0777);
    mkdir("sdmc:/switch/switch-home", 0777);
    FILE* file = std::fopen(STATE_PATH, "w");
    if (!file)
        return false;
    std::fprintf(file, "fails=%d\nstable=%s\nrolled_from=%s\n", state.fails, state.stable.c_str(),
        state.rolledFrom.c_str());
    bool ok = std::fflush(file) == 0;
    return std::fclose(file) == 0 && ok;
}

void writeNotice(const char* what, const char* undo)
{
    FILE* file = std::fopen(NOTICE_PATH, "w");
    if (!file)
        return;
    char when[32] = "";
    std::time_t now = std::time(nullptr);
    if (std::tm* tm = std::localtime(&now))
        std::strftime(when, sizeof when, "%d/%m/%Y %H:%M", tm);
    std::fprintf(file,
        "Switch Home - modo de seguranca (%s)\n\n"
        "A HOME %s nao conseguiu abrir em %d inicios seguidos.\n"
        "%s\n\n"
        "Para desfazer:\n%s\n",
        when, updater::currentVersion(), TRIES, what, undo);
    std::fclose(file);
}

// Troca path por bak; o atual fica em path.failed para analise.
bool restoreBak(const std::string& path)
{
    const std::string bak = path + ".bak", failed = path + ".failed";
    std::remove(failed.c_str());
    if (std::rename(path.c_str(), failed.c_str()) != 0)
        return false;
    if (std::rename(bak.c_str(), path.c_str()) == 0)
        return true;
    std::rename(failed.c_str(), path.c_str());
    return false;
}

bool rollback()
{
    const std::string exefs = updater::EXEFS_PATH, romfs = updater::ROMFS_PATH;
    if (!exists(exefs + ".bak") || !exists(romfs + ".bak"))
        return false;
    if (!restoreBak(romfs))
        return false;
    if (restoreBak(exefs))
    {
        // Um romfs.bin.new pendente e da versao que caiu (ou de outra): entraria por
        // cima do romfs antigo no proximo boot e misturaria versoes.
        std::remove((romfs + ".new").c_str());
        return true;
    }
    // Sem o exefs antigo nao adianta o romfs antigo: desfaz para nao misturar versoes.
    std::rename(romfs.c_str(), (romfs + ".bak").c_str());
    std::rename((romfs + ".failed").c_str(), romfs.c_str());
    return false;
}

bool disableOverride()
{
    const std::string exefs = updater::EXEFS_PATH, off = exefs + ".off";
    std::remove(off.c_str());
    return std::rename(exefs.c_str(), off.c_str()) == 0;
}

void reboot()
{
    if (R_SUCCEEDED(appletStartRebootSequence()))
    {
        // O am pede para a HOME sair durante a sequencia: atende as mensagens por
        // ate 10 s; se nao reiniciou ate la, tenta pelo spsm.
        u64 start = armGetSystemTick();
        while (armTicksToNs(armGetSystemTick() - start) < 10000000000ull && appletMainLoop())
            svcSleepThread(100000000ull);
    }
    if (R_SUCCEEDED(spsmInitialize()))
    {
        spsmShutdown(true);
        spsmExit();
    }
    // Se nem assim reiniciou, segue o boot: a troca ja vale no proximo inicio.
}

bool g_active = false;

// O laco da interface fica parado enquanto um jogo esta na frente; por isso a
// marca de "de pe" vem de uma thread propria, e nao do mainLoop.
// Thread do libnx (como o resto da HOME), nao std::thread: no boot como qlaunch o
// std::thread derrubou a HOME (e o am junto, 2128-0100) antes do primeiro log.
// Se a thread nao abrir, segue sem marcar: so custa o contador nao zerar sozinho.
Thread g_stableThread;

void stableThreadMain(void*)
{
    svcSleepThread((s64)STABLE_SECONDS * 1000000000ll);
    markStable();
}

void startStableTimer()
{
    if (R_FAILED(threadCreate(&g_stableThread, stableThreadMain, nullptr, nullptr, 0x4000, 0x2C, -2)))
    {
        bootTrace("stable thread falhou (create)");
        return;
    }
    if (R_FAILED(threadStart(&g_stableThread)))
    {
        bootTrace("stable thread falhou (start)");
        threadClose(&g_stableThread);
    }
}

} // namespace

void onBoot()
{
    if (!envIsNso())
        return;
    State state = load();
    state.fails++;
    if (state.fails < TRIES)
    {
        g_active = save(state);
        if (g_active)
            startStableTimer();
        return;
    }

    const std::string current = updater::currentVersion();
    bool neverStable          = state.stable != current;
    bool alreadyRolled        = !state.rolledFrom.empty();
    state.fails               = 0;

    if (neverStable && !alreadyRolled && rollback())
    {
        state.rolledFrom = current;
        save(state);
        writeNotice("O console voltou para a versao anterior da Switch Home (copia do ultimo update).",
            "- A versao que falhou ficou em /atmosphere/contents/0100000000001000/exefs.nsp.failed\n"
            "  e /switch/switch-home/romfs.bin.failed.\n"
            "- Para tentar de novo, atualize pela tela de Sistema da Switch Home.");
        reboot();
        return;
    }

    if (disableOverride())
    {
        state.rolledFrom.clear();
        save(state);
        writeNotice("O console voltou para o HOME original da Nintendo.",
            "- Renomeie /atmosphere/contents/0100000000001000/exefs.nsp.off para exefs.nsp\n"
            "  (pelo FTP ou por um gerenciador de arquivos) e reinicie.");
        reboot();
        return;
    }

    // Nao deu para trocar nada (cartao protegido?): segue tentando abrir.
    g_active = save(state);
    if (g_active)
        startStableTimer();
}

void bootTrace(const char* step, bool first)
{
    if (!envIsNso())
        return;
    FILE* file = std::fopen("sdmc:/switch/switch-home/boot-trace.log", first ? "w" : "a");
    if (!file)
        return;
    std::fprintf(file, "%s\n", step);
    std::fclose(file);
}

void markStable()
{
    // Thread do timer e mainLoop podem chamar juntas: so a primeira grava o boot.ini.
    static Mutex lock = 0;
    mutexLock(&lock);
    bool active = g_active;
    g_active    = false;
    mutexUnlock(&lock);
    if (!active)
        return;
    State state  = load();
    state.fails  = 0;
    state.stable = updater::currentVersion();
    state.rolledFrom.clear(); // a versao atual funciona: um proximo update ruim pode voltar de novo
    save(state);
}

} // namespace safemode
