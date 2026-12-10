#include "i18n.hpp"

#include "config.hpp"

#include <cstdarg>
#include <cstdio>
#include <string_view>
#include <switch.h>
#include <unordered_map>

namespace i18n
{
namespace
{

struct Entry
{
    const char* pt;
    const char* en;
};

const Entry ENGLISH[] = {
#include "i18n/en_common.inc"
#include "i18n/en_home.inc"
#include "i18n/en_settings.inc"
#include "i18n/en_screens.inc"
#include "i18n/en_system.inc"
#include "i18n/en_store.inc"
};

Lang systemLanguage()
{
    Lang lang = Lang::En;
    if (R_SUCCEEDED(setInitialize()))
    {
        u64 code         = 0;
        SetLanguage set  = SetLanguage_ENUS;
        if (R_SUCCEEDED(setGetSystemLanguage(&code)) && R_SUCCEEDED(setMakeLanguage(code, &set)))
            lang = (set == SetLanguage_PT || set == SetLanguage_PTBR) ? Lang::Pt : Lang::En;
        setExit();
    }
    return lang;
}

const std::unordered_map<std::string_view, const char*>& table()
{
    static const std::unordered_map<std::string_view, const char*> map = []
    {
        std::unordered_map<std::string_view, const char*> out;
        out.reserve(sizeof ENGLISH / sizeof ENGLISH[0]);
        for (const auto& entry : ENGLISH)
            out.emplace(entry.pt, entry.en); // chave repetida: vale a primeira
        return out;
    }();
    return map;
}

} // namespace

Lang language()
{
    // Magic static: thread-safe mesmo se a primeira chamada vier de duas threads.
    static const Lang resolved = []
    {
        std::string value = setting();
        if (value == "pt")
            return Lang::Pt;
        if (value == "en")
            return Lang::En;
        return systemLanguage();
    }();
    return resolved;
}

std::string setting()
{
    std::string value = config::get("language", "auto");
    return value == "pt" || value == "en" ? value : "auto";
}

void setSetting(const std::string& value)
{
    config::set("language", value); // vale ao reabrir o HOME (os textos ja montados nao mudam)
}

const char* tr(const char* pt)
{
    if (!pt || language() == Lang::Pt)
        return pt;
    const auto& map = table();
    auto found      = map.find(pt);
    return found == map.end() ? pt : found->second;
}

std::string tr(const std::string& pt)
{
    if (language() == Lang::Pt)
        return pt;
    const auto& map = table();
    auto found      = map.find(pt);
    return found == map.end() ? pt : std::string(found->second);
}

std::string format(const char* fmt, ...)
{
    char buffer[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buffer, sizeof buffer, fmt, args);
    va_end(args);
    return buffer;
}

} // namespace i18n
