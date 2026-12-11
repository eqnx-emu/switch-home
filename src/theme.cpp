#include "theme.hpp"
#include "config.hpp"
#include "ui.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <dirent.h>
#include <map>

namespace theme
{
namespace
{

std::string packDir(const std::string& name)
{
    return name.empty() ? "" : std::string(THEMES_DIR) + name + "/";
}

std::map<std::string, std::string> readIni(const std::string& path)
{
    std::map<std::string, std::string> map;
    FILE* file = std::fopen(path.c_str(), "r");
    if (!file)
        return map;
    char line[512];
    while (std::fgets(line, sizeof line, file))
    {
        std::string text = line;
        while (!text.empty() && (text.back() == '\n' || text.back() == '\r' || text.back() == ' '))
            text.pop_back();
        size_t eq = text.find('=');
        if (eq == std::string::npos || eq == 0 || text[0] == '#' || text[0] == ';' || text[0] == '[')
            continue;
        std::string key = text.substr(0, eq);
        while (!key.empty() && key.back() == ' ')
            key.pop_back();
        std::string value = text.substr(eq + 1);
        while (!value.empty() && value.front() == ' ')
            value.erase(0, 1);
        map[key] = value;
    }
    std::fclose(file);
    return map;
}

// "#rrggbb" ou "rrggbb" -> cor; devolve false se invalido.
bool parseColor(const std::string& text, NVGcolor& out)
{
    std::string hex = text;
    if (!hex.empty() && hex[0] == '#')
        hex.erase(0, 1);
    if (hex.size() != 6 || hex.find_first_not_of("0123456789abcdefABCDEF") != std::string::npos)
        return false;
    unsigned long value = std::strtoul(hex.c_str(), nullptr, 16);
    out = nvgRGB((value >> 16) & 0xFF, (value >> 8) & 0xFF, value & 0xFF);
    return true;
}

} // namespace

std::vector<std::string> list()
{
    std::vector<std::string> names;
    DIR* dir = opendir(THEMES_DIR);
    if (!dir)
        return names;
    while (dirent* entry = readdir(dir))
    {
        std::string name = entry->d_name;
        if (name.empty() || name[0] == '.')
            continue;
        std::string ini = packDir(name) + "theme.ini";
        if (config::exists(ini.c_str()))
            names.push_back(name);
    }
    closedir(dir);
    std::sort(names.begin(), names.end());
    return names;
}

std::string active()
{
    std::string name = config::get("theme_pack");
    if (name.empty())
        return "";
    std::string ini = packDir(name) + "theme.ini";
    return config::exists(ini.c_str()) ? name : "";
}

void setActive(const std::string& name)
{
    config::set("theme_pack", name);
}

namespace
{
int clampHour(uint64_t value, int fallback)
{
    return value <= 23 ? (int)value : fallback;
}

int currentHour()
{
    std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_r(&now, &local);
    return local.tm_hour;
}
} // namespace

bool isAuto()
{
    return config::getBool("theme_auto", false);
}

Mode mode()
{
    if (isAuto())
        return Mode::Auto;
    return ui::readDarkTheme() ? Mode::Dark : Mode::Light;
}

void setMode(Mode mode)
{
    config::setBool("theme_auto", mode == Mode::Auto);
    if (mode != Mode::Auto)
        ui::writeDarkTheme(mode == Mode::Dark);
}

int lightHour()
{
    return clampHour(config::getU64("theme_light_hour", 7), 7);
}

int darkHour()
{
    return clampHour(config::getU64("theme_dark_hour", 19), 19);
}

void setHours(int light, int dark)
{
    config::Batch batch;
    config::setU64("theme_light_hour", (uint64_t)std::clamp(light, 0, 23));
    config::setU64("theme_dark_hour", (uint64_t)std::clamp(dark, 0, 23));
}

bool darkAt(int hour)
{
    int light = lightHour(), dark = darkHour();
    if (light == dark)
        return false; // horarios iguais: fica claro
    // Claro de light ate dark (pode virar a meia-noite se light > dark).
    bool isLight = light < dark ? (hour >= light && hour < dark) : (hour >= light || hour < dark);
    return !isLight;
}

bool wantDark()
{
    switch (mode())
    {
        case Mode::Dark:
            return true;
        case Mode::Auto:
            return darkAt(currentHour());
        default:
            return false;
    }
}

std::string nextChange()
{
    if (mode() != Mode::Auto || lightHour() == darkHour())
        return "";
    int hour = darkAt(currentHour()) ? lightHour() : darkHour();
    char text[8];
    std::snprintf(text, sizeof text, "%02d:00", hour);
    return text;
}

namespace
{

// Foco na cor da tinta do tema, nao no azul padrao do borealis (pouco contraste no creme).
// Vale para os dois temas do borealis, que o sistema escolhe sozinho.
void applyFocusColor()
{
    for (brls::Theme* t : { &brls::Theme::getLightTheme(), &brls::Theme::getDarkTheme() })
    {
        t->addColor("brls/highlight/color1", ui::INK);
        t->addColor("brls/highlight/color2", ui::INK);
    }
}

bool applyPalette(bool darkFallback)
{
    std::string name = active();
    if (name.empty())
    {
        ui::applyTheme(darkFallback);
        return darkFallback;
    }
    auto ini  = readIni(packDir(name) + "theme.ini");
    bool dark = ini.count("base") ? ini["base"] == "dark" : darkFallback;
    ui::applyTheme(dark);
    NVGcolor color;
    if (parseColor(ini["cream"], color))
        ui::CREAM = color;
    if (parseColor(ini["ink"], color))
        ui::INK = color;
    if (parseColor(ini["muted"], color))
        ui::MUTED = color;
    if (parseColor(ini["band"], color))
        ui::BAND = color;
    if (parseColor(ini["surface"], color))
        ui::SURFACE = color;
    return dark;
}

} // namespace

bool apply(bool darkFallback)
{
    bool dark = applyPalette(darkFallback);
    applyFocusColor();
    return dark;
}

std::string file(const std::string& relative, const std::string& fallback)
{
    std::string dir = packDir(active());
    if (!dir.empty())
    {
        std::string path = dir + relative;
        if (config::exists(path.c_str()))
            return path;
    }
    return fallback;
}

std::string soundsDir()
{
    std::string dir = packDir(active());
    if (!dir.empty() && config::exists((dir + "sounds").c_str()))
        return dir + "sounds/";
    if (config::exists("sdmc:/switch/switch-home/sounds"))
        return "sdmc:/switch/switch-home/sounds/";
    return "";
}

} // namespace theme
