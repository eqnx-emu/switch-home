#pragma once
// Traducao da interface. O texto em portugues e a chave: tr("Abrir") devolve "Open"
// em ingles, ou o proprio texto quando falta traducao. As tabelas ficam em
// src/i18n/en_*.inc ({"portugues", "english"},).
// O idioma e lido uma vez (config "language": auto, pt ou en); trocar vale ao reabrir o HOME.
#include <string>

namespace i18n
{
enum class Lang
{
    Pt,
    En
};

Lang language();
inline bool english() { return language() == Lang::En; }

// Valor salvo: "auto" (idioma do console), "pt" ou "en".
std::string setting();
void setSetting(const std::string& value);

const char* tr(const char* pt);
std::string tr(const std::string& pt);

// snprintf com o formato ja traduzido: format(tr("%d jogos"), n).
std::string format(const char* fmt, ...);
} // namespace i18n

using i18n::tr;
