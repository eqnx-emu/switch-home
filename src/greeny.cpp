#include "greeny.hpp"
#include "config.hpp"

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <map>
#include <sys/stat.h>

namespace greeny
{
namespace
{

const char* DATA_DIR = "sdmc:/config/greeny";

std::string trim(const std::string& text)
{
    size_t start = 0, end = text.size();
    while (start < end && (unsigned char)text[start] <= ' ')
        start++;
    while (end > start && (unsigned char)text[end - 1] <= ' ')
        end--;
    return text.substr(start, end - start);
}

// Le linhas sem \r\n. false se o arquivo nao existe.
bool readLines(const std::string& path, std::vector<std::string>& out)
{
    FILE* file = std::fopen(path.c_str(), "r");
    if (!file)
        return false;
    char line[1024];
    while (std::fgets(line, sizeof line, file))
    {
        std::string text = line;
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
            text.pop_back();
        out.push_back(text);
    }
    std::fclose(file);
    return true;
}

std::string titleFile(const char* folder, uint64_t programId)
{
    char path[96];
    std::snprintf(path, sizeof path, "%s/%s/%016llX.txt", DATA_DIR, folder, (unsigned long long)programId);
    return path;
}

int64_t mtimeOf(const std::string& path)
{
    struct stat info;
    if (::stat(path.c_str(), &info) != 0)
        return -1;
    return (int64_t)info.st_mtime;
}

// Idioma dos textos: o Greeny so tem espanhol e ingles. Segue o "lang" do Greeny;
// em "auto" (ou sem config) usa ingles, com o espanhol de reserva.
bool preferSpanish()
{
    std::vector<std::string> lines;
    if (!readLines(std::string(DATA_DIR) + "/config.ini", lines))
        return false;
    for (const auto& line : lines)
    {
        size_t eq = line.find('=');
        if (eq != std::string::npos && trim(line.substr(0, eq)) == "lang")
            return trim(line.substr(eq + 1)) == "es";
    }
    return false;
}

Tier tierFor(const std::string& text, int points)
{
    if (text == "oro")
        return Tier::Gold;
    if (text == "plata")
        return Tier::Silver;
    if (text == "bronce")
        return Tier::Bronze;
    return points <= 10 ? Tier::Bronze : points <= 25 ? Tier::Silver : Tier::Gold;
}

// Cada troca de foco consultava o cartao 5 vezes (stat). Os arquivos do Greeny so mudam
// quando um jogo roda, entao reconferir a cada poucos segundos basta.
using Clock = std::chrono::steady_clock;
constexpr auto RECHECK = std::chrono::seconds(3);

struct CacheEntry
{
    Clock::time_point checkedAt;
    bool checked         = false;
    int64_t infoTime     = -2;
    int64_t unlockedTime = -2;
    int64_t progressTime = -2;
    std::vector<Achievement> items;
};

std::map<uint64_t, CacheEntry>& cache()
{
    static std::map<uint64_t, CacheEntry> map;
    return map;
}

std::vector<Achievement> load(uint64_t programId)
{
    std::vector<Achievement> items;
    std::vector<std::string> lines;
    if (!readLines(titleFile("info", programId), lines))
        return items;

    // info: secoes [id] com chave = valor.
    bool spanish = preferSpanish();
    std::map<std::string, std::string> fields;
    std::string currentId;
    auto flush = [&]()
    {
        if (currentId.empty())
            return;
        Achievement item;
        item.id          = currentId;
        std::string name = fields["name"], nameEn = fields["name.en"];
        std::string desc = fields["desc"], descEn = fields["desc.en"];
        item.name        = spanish ? (name.empty() ? nameEn : name) : (nameEn.empty() ? name : nameEn);
        item.desc        = spanish ? (desc.empty() ? descEn : desc) : (descEn.empty() ? desc : descEn);
        if (item.name.empty())
            item.name = currentId;
        if (!fields["points"].empty())
            item.points = std::atoi(fields["points"].c_str());
        item.tier = tierFor(fields["tier"], item.points);
        items.push_back(std::move(item));
        fields.clear();
    };
    for (const auto& raw : lines)
    {
        std::string line = trim(raw);
        if (line.empty() || line[0] == '#' || line[0] == ';')
            continue;
        if (line.front() == '[' && line.back() == ']')
        {
            flush();
            currentId = trim(line.substr(1, line.size() - 2));
            continue;
        }
        size_t eq = line.find('=');
        if (eq != std::string::npos && !currentId.empty())
            fields[trim(line.substr(0, eq))] = trim(line.substr(eq + 1));
    }
    flush();

    std::map<std::string, size_t> byId;
    for (size_t i = 0; i < items.size(); i++)
        byId[items[i].id] = i;

    // unlocked: id|unix_time|verified
    lines.clear();
    if (readLines(titleFile("unlocked", programId), lines))
        for (const auto& raw : lines)
        {
            std::string line = trim(raw);
            size_t bar       = line.find('|');
            auto it          = byId.find(trim(line.substr(0, bar)));
            if (it == byId.end())
                continue;
            Achievement& item = items[it->second];
            item.unlocked     = true;
            item.verified     = true;
            if (bar != std::string::npos)
            {
                size_t bar2     = line.find('|', bar + 1);
                item.unlockedAt = std::strtoull(line.substr(bar + 1, bar2 - bar - 1).c_str(), nullptr, 10);
                if (bar2 != std::string::npos)
                    item.verified = trim(line.substr(bar2 + 1)) != "0";
            }
        }

    // progress: id valor
    lines.clear();
    if (readLines(titleFile("progress", programId), lines))
        for (const auto& raw : lines)
        {
            std::string line = trim(raw);
            size_t space     = line.find_first_of(" \t");
            if (space == std::string::npos)
                continue;
            auto it = byId.find(line.substr(0, space));
            if (it == byId.end())
                continue;
            items[it->second].hasProgress = true;
            items[it->second].progress    = std::atoll(trim(line.substr(space)).c_str());
        }

    // Desbloqueadas primeiro (mais recentes no topo), depois as que faltam na ordem do Greeny.
    std::stable_sort(items.begin(), items.end(),
        [](const Achievement& a, const Achievement& b)
        {
            if (a.unlocked != b.unlocked)
                return a.unlocked;
            if (a.unlocked)
                return a.unlockedAt > b.unlockedAt;
            return false;
        });
    return items;
}

const std::vector<Achievement>& cached(uint64_t programId)
{
    CacheEntry& entry = cache()[programId];
    auto now          = Clock::now();
    if (entry.checked && now - entry.checkedAt < RECHECK)
        return entry.items;
    entry.checked     = true;
    entry.checkedAt   = now;
    int64_t info      = mtimeOf(titleFile("info", programId));
    int64_t unlocked  = mtimeOf(titleFile("unlocked", programId));
    int64_t progress  = mtimeOf(titleFile("progress", programId));
    if (info != entry.infoTime || unlocked != entry.unlockedTime || progress != entry.progressTime)
    {
        entry.infoTime     = info;
        entry.unlockedTime = unlocked;
        entry.progressTime = progress;
        entry.items        = info < 0 ? std::vector<Achievement>() : load(programId);
    }
    return entry.items;
}

} // namespace

bool installed()
{
    static Clock::time_point checkedAt;
    static bool checked = false, result = false;
    auto now            = Clock::now();
    if (!checked || now - checkedAt >= RECHECK)
    {
        checked   = true;
        checkedAt = now;
        result    = config::exists(DATA_DIR) || config::exists(APP_PATH);
    }
    return result;
}

bool enabled()
{
    return config::getBool("greeny", false) && installed();
}

void setEnabled(bool on)
{
    config::setBool("greeny", on);
}

Summary summary(uint64_t programId)
{
    Summary out;
    if (!programId || !enabled())
        return out;
    for (const auto& item : cached(programId))
    {
        out.total++;
        out.totalPoints += item.points;
        if (item.unlocked)
        {
            out.unlocked++;
            if (item.verified)
                out.points += item.points;
        }
    }
    return out;
}

std::vector<Achievement> list(uint64_t programId)
{
    if (!programId || !enabled())
        return {};
    return cached(programId);
}

} // namespace greeny
