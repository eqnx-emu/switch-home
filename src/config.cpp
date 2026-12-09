#include "config.hpp"

#include <cstdio>
#include <cstdlib>
#include <map>
#include <sys/stat.h>

namespace config
{
namespace
{

const char* DIR  = "sdmc:/switch/switch-home";
const char* FILE_PATH = "sdmc:/switch/switch-home/config.ini";

std::map<std::string, std::string>& values()
{
    static std::map<std::string, std::string> map;
    static bool loaded = false;
    if (!loaded)
    {
        loaded     = true;
        FILE* file = std::fopen(FILE_PATH, "r");
        if (file)
        {
            char line[4096];
            while (std::fgets(line, sizeof line, file))
            {
                std::string text = line;
                while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
                    text.pop_back();
                size_t eq = text.find('=');
                if (eq == std::string::npos || eq == 0 || text[0] == '#')
                    continue;
                map[text.substr(0, eq)] = text.substr(eq + 1);
            }
            std::fclose(file);
        }
    }
    return map;
}

void save()
{
    ::mkdir(DIR, 0777);
    FILE* file = std::fopen(FILE_PATH, "w");
    if (!file)
        return;
    for (const auto& entry : values())
        std::fprintf(file, "%s=%s\n", entry.first.c_str(), entry.second.c_str());
    std::fclose(file);
}

} // namespace

std::string get(const std::string& key, const std::string& fallback)
{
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
    auto& map = values();
    if (value.empty())
        map.erase(key);
    else
        map[key] = value;
    save();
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

bool exists(const char* path)
{
    struct stat info;
    return ::stat(path, &info) == 0;
}

} // namespace config
