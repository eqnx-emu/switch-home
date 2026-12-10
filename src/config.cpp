#include "config.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <mutex>
#include <sys/stat.h>

#ifdef __SWITCH__
#include <switch.h>
#endif

namespace config
{
namespace
{

const char* DIR       = "sdmc:/switch/switch-home";
const char* FILE_PATH = "sdmc:/switch/switch-home/config.ini";
const char* TMP_PATH  = "sdmc:/switch/switch-home/config.ini.tmp";
const char* BAK_PATH  = "sdmc:/switch/switch-home/config.ini.bak";

std::recursive_mutex& lock()
{
    static std::recursive_mutex mutex;
    return mutex;
}

int batchDepth = 0;
bool dirty     = false;

bool load(const char* path, std::map<std::string, std::string>& map)
{
    FILE* file = std::fopen(path, "r");
    if (!file)
        return false;
    // Linha inteira, sem limite fixo (listas de ordem com muitos jogos passam de 4 KB).
    std::string text;
    int c;
    auto flush = [&]
    {
        while (!text.empty() && text.back() == '\r')
            text.pop_back();
        size_t eq = text.find('=');
        if (eq != std::string::npos && eq != 0 && text[0] != '#')
            map[text.substr(0, eq)] = text.substr(eq + 1);
        text.clear();
    };
    while ((c = std::fgetc(file)) != EOF)
    {
        if (c == '\n')
            flush();
        else
            text += (char)c;
    }
    flush();
    std::fclose(file);
    return true;
}

std::map<std::string, std::string>& values()
{
    static std::map<std::string, std::string> map;
    static bool loaded = false;
    if (!loaded)
    {
        loaded = true;
        // Sem config.ini: o desligamento pode ter caido entre as trocas da gravacao.
        // O .bak e a versao anterior completa.
        if (!load(FILE_PATH, map))
            load(BAK_PATH, map);
    }
    return map;
}

bool save()
{
    ::mkdir(DIR, 0777);
    FILE* file = std::fopen(TMP_PATH, "w");
    if (!file)
        return false;
    bool ok = true;
    for (const auto& entry : values())
        if (std::fprintf(file, "%s=%s\n", entry.first.c_str(), entry.second.c_str()) < 0)
            ok = false;
    if (std::fflush(file) != 0)
        ok = false;
    if (std::fclose(file) != 0)
        ok = false;
    if (!ok)
    {
        std::remove(TMP_PATH); // cartao cheio ou erro: o config.ini antigo continua intacto
        return false;
    }
    // rename nao sobrescreve no FAT do Switch: guarda o atual como .bak, troca, apaga o .bak.
    std::remove(BAK_PATH);
    bool hadFile = std::rename(FILE_PATH, BAK_PATH) == 0;
    if (std::rename(TMP_PATH, FILE_PATH) != 0)
    {
        if (hadFile)
            std::rename(BAK_PATH, FILE_PATH);
        std::remove(TMP_PATH);
        return false;
    }
    std::remove(BAK_PATH);
    return true;
}

// Falha ao gravar deixa dirty ligado: a proxima gravacao leva a mudanca junto.
void changed()
{
    dirty = true;
    if (batchDepth == 0 && save())
        dirty = false;
}

} // namespace

Batch::Batch()
{
    lock().lock();
    batchDepth++;
}

Batch::~Batch()
{
    if (--batchDepth == 0 && dirty && save())
        dirty = false;
    lock().unlock();
}

std::string get(const std::string& key, const std::string& fallback)
{
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto& map = values();
    auto it   = map.find(key);
    return it == map.end() ? fallback : it->second;
}

bool getBool(const std::string& key, bool fallback)
{
    std::string value = get(key);
    if (value.empty())
        return fallback;
    return value == "1" || value == "true" || value == "on";
}

uint64_t getU64(const std::string& key, uint64_t fallback)
{
    std::string value = get(key);
    if (value.empty())
        return fallback;
    return std::strtoull(value.c_str(), nullptr, 16);
}

void set(const std::string& key, const std::string& value)
{
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto& map = values();
    auto it   = map.find(key);
    if (value.empty())
    {
        if (it == map.end())
            return; // nada mudou: nao grava
        map.erase(it);
    }
    else
    {
        if (it != map.end() && it->second == value)
            return;
        map[key] = value;
    }
    changed();
}

void setBool(const std::string& key, bool value)
{
    set(key, value ? "1" : "0");
}

void setU64(const std::string& key, uint64_t value)
{
    char text[24];
    std::snprintf(text, sizeof text, "%016llx", (unsigned long long)value);
    set(key, value ? text : "");
}

std::vector<std::string> getList(const std::string& key)
{
    std::vector<std::string> out;
    std::string value = get(key);
    size_t start      = 0;
    while (start < value.size())
    {
        size_t bar = value.find('|', start);
        if (bar == std::string::npos)
            bar = value.size();
        if (bar > start)
            out.push_back(value.substr(start, bar - start));
        start = bar + 1;
    }
    return out;
}

void setList(const std::string& key, const std::vector<std::string>& list)
{
    std::string value;
    for (const auto& item : list)
    {
        if (!value.empty())
            value += '|';
        value += item;
    }
    set(key, value);
}

bool isEmummc()
{
    static int cached = -1;
    if (cached < 0)
    {
#ifdef __SWITCH__
        // Atmosphere: ExosphereEmummcType (65007) e diferente de 0 no emuMMC.
        // Se o spl falhar, nao guarda o resultado: tenta de novo na proxima vez.
        if (R_SUCCEEDED(splInitialize()))
        {
            u64 type = 0;
            if (R_SUCCEEDED(splGetConfig((SplConfigItem)65007, &type)))
                cached = type ? 1 : 0;
            splExit();
        }
#else
        cached = 0;
#endif
    }
    return cached == 1;
}

namespace
{
const char* EMU_PREFIX = "emu.";
const char* EMU_MARK   = "emu.layout";

bool isLayoutKey(const std::string& key)
{
    return key.rfind("order_", 0) == 0 || key.rfind("folders_", 0) == 0 || key.rfind("folder_", 0) == 0;
}

// Primeira vez no emuMMC: comeca com uma copia do layout que ja existe.
void forkLayout()
{
    Batch batch;
    auto& map = values();
    if (map.count(EMU_MARK))
        return;
    std::vector<std::pair<std::string, std::string>> copies;
    for (const auto& entry : map)
        if (isLayoutKey(entry.first))
            copies.emplace_back(EMU_PREFIX + entry.first, entry.second);
    for (const auto& copy : copies)
        map[copy.first] = copy.second;
    map[EMU_MARK] = "1";
    changed();
}
}

std::string layoutKey(const std::string& key)
{
    if (!isEmummc())
        return key;
    static bool forked = false;
    if (!forked)
    {
        forked = true;
        forkLayout();
    }
    return EMU_PREFIX + key;
}

bool exists(const char* path)
{
    struct stat info;
    return ::stat(path, &info) == 0;
}

} // namespace config
