// Configuracoes do console e do Switch Home (equivalente ao menu de ajustes do uLaunch).

#include "settings_activity.hpp"
#include "config.hpp"
#include "greeny.hpp"
#include "system_applet.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "updater.hpp"

#include <cstdio>
#include <cstring>
#include <switch.h>
#include <switch/applets/swkbd.h>

using namespace ui;

extern "C" {
extern TimeServiceType __nx_time_service_type;
}

// ------------------------------------------------------------------ utilitarios

bool askText(const std::string& header, const std::string& initial, int maxLength, std::string& out)
{
    SwkbdConfig kbd;
    if (R_FAILED(swkbdCreate(&kbd, 0)))
        return false;
    swkbdConfigMakePresetDefault(&kbd);
    swkbdConfigSetHeaderText(&kbd, header.c_str());
    swkbdConfigSetInitialText(&kbd, initial.c_str());
    swkbdConfigSetStringLenMax(&kbd, (u32)maxLength);
    std::vector<char> buffer((size_t)maxLength * 4 + 1, 0);
    Result rc = swkbdShow(&kbd, buffer.data(), buffer.size());
    swkbdClose(&kbd);
    if (R_FAILED(rc))
        return false;
    out = buffer.data();
    return true;
}

namespace
{
brls::Box* makeChoiceButton(const std::string& text, bool selected)
{
    auto* item = new brls::Box(brls::Axis::ROW);
    item->setHeight(58);
    item->setPadding(0, 22, 0, 22);
    item->setMarginBottom(6);
    item->setCornerRadius(10);
    item->setAlignItems(brls::AlignItems::CENTER);
    item->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    item->setBackgroundColor(selected ? BAND : CREAM);
    item->setFocusable(true);
    item->setHighlightCornerRadius(12);
    item->setHideHighlightBackground(true);
    item->addView(makeLabel(text, TEXT_BOLD, 21, INK));
    if (selected)
        item->addView(makeLabel("atual", TEXT, 17, MUTED));
    item->addGestureRecognizer(new brls::TapGestureRecognizer(item));
    return item;
}
} // namespace

void chooseOption(const std::string& title, const std::vector<std::string>& options, int current,
    std::function<void(int)> onPick)
{
    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(640);
    panel->setMaxHeight(620);
    panel->setPadding(30, 30, 24, 30);
    panel->setCornerRadius(18);
    panel->setBackgroundColor(SURFACE);
    panel->addView(makeLabel(title, DISPLAY_BOLD, 40, INK));

    auto* scroll = new brls::ScrollingFrame();
    scroll->setMarginTop(16);
    scroll->setGrow(1);
    scroll->setShrink(1);
    scroll->setHeight((float)std::min<size_t>(options.size(), 7) * 64);
    auto* content = new brls::Box(brls::Axis::COLUMN);
    brls::View* focus = nullptr;
    for (size_t i = 0; i < options.size(); i++)
    {
        auto* item = makeChoiceButton(options[i], (int)i == current);
        item->registerClickAction(
            [i, onPick](brls::View*)
            {
                brls::Application::popActivity(brls::TransitionAnimation::FADE,
                    [i, onPick]
                    {
                        if (onPick)
                            onPick((int)i);
                    });
                return true;
            });
        content->addView(item);
        if ((int)i == current || !focus)
            focus = item;
    }
    scroll->setContentView(content);
    panel->addView(scroll);
    backdrop->addView(panel);
    backdrop->registerAction("Voltar", brls::BUTTON_B,
        [](brls::View*)
        {
            brls::Application::popActivity();
            return true;
        });

    brls::Application::pushActivity(new OverlayActivity(backdrop));
    if (focus)
        brls::Application::giveFocus(focus);
}

// ------------------------------------------------------------------ tela

SettingsActivity::SettingsActivity(SettingsContext context)
    : context(std::move(context))
{
}

void SettingsActivity::toast(const std::string& text)
{
    if (!toastBox)
        return;
    toastLabel->setText(text);
    toastBox->setVisibility(brls::Visibility::VISIBLE);
    brls::cancelDelay(toastDelay);
    auto* box  = toastBox;
    toastDelay = brls::delay(2600, [box] { box->setVisibility(brls::Visibility::GONE); });
}

void SettingsActivity::section(const std::string& title)
{
    auto* label = makeLabel(spaced(title), TEXT_BOLD, 14, MUTED);
    label->setMarginTop(list->getChildren().empty() ? 0 : 26);
    label->setMarginBottom(10);
    list->addView(label);
}

void SettingsActivity::addRow(const std::string& title, std::function<std::string()> read, std::function<void()> action)
{
    auto* row = new brls::Box(brls::Axis::ROW);
    row->setHeight(66);
    row->setPadding(0, 24, 0, 24);
    row->setMarginBottom(8);
    row->setCornerRadius(12);
    row->setBackgroundColor(SURFACE);
    row->setAlignItems(brls::AlignItems::CENTER);
    row->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    row->setFocusable(true);
    row->setHighlightCornerRadius(14);
    row->setHideHighlightBackground(true);
    row->addView(makeLabel(title, TEXT_BOLD, 21, INK));
    auto* value = makeLabel(read ? read() : "", TEXT, 19, action ? INK : MUTED);
    value->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    row->addView(value);
    if (action)
    {
        row->registerClickAction(
            [this, action](brls::View*)
            {
                action();
                refresh();
                return true;
            });
        row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
    }
    list->addView(row);
    if (!firstRow)
        firstRow = row;
    rows.push_back({ value, read });
}

void SettingsActivity::addToggle(const std::string& title, std::function<bool()> get, std::function<void(bool)> set)
{
    addRow(
        title, [get] { return get() ? std::string("Ligado") : std::string("Desligado"); },
        [get, set] { set(!get()); });
}

void SettingsActivity::refresh()
{
    for (auto& row : rows)
        if (row.value && row.read)
            row.value->setText(row.read());
}

brls::View* SettingsActivity::createContentView()
{
    auto* root = new brls::Box(brls::Axis::COLUMN);
    root->setDimensions(1280, 720);
    root->setBackgroundColor(CREAM);

    auto* top = new brls::Box(brls::Axis::ROW);
    top->setHeight(92);
    top->setPadding(0, 64, 0, 64);
    top->setAlignItems(brls::AlignItems::CENTER);
    top->addView(makeLabel("CONFIGURACOES", DISPLAY, 44, INK));
    root->addView(top);

    auto* scroll = new brls::ScrollingFrame();
    scroll->setGrow(1);
    // ScrollingFrame nao aceita padding (brls::fatal); o recuo fica todo na lista.
    list = new brls::Box(brls::Axis::COLUMN);
    list->setPadding(10 + 6, 64 + 6, 30 + 30, 64 + 6);

    // Diagnostico do crash ao abrir Ajustes: cada secao deixa uma linha no applet.log.
    // Uma secao com erro vira um aviso na lista em vez de derrubar a HOME (e o am).
    // Sem "erro em" depois da ultima linha = abort/data abort dentro daquela secao.
    auto guarded = [this](const char* name, void (SettingsActivity::*build)())
    {
        sysapp::log("ajustes: %s", name);
        std::string error;
        try
        {
            (this->*build)();
            return;
        }
        catch (const std::exception& e)
        {
            error = e.what();
        }
        catch (...)
        {
            error = "excecao desconhecida";
        }
        sysapp::log("ajustes: erro em %s: %s", name, error.c_str());
        list->addView(makeLabel(std::string("Erro ao montar ") + name, TEXT, 18, MUTED));
    };
    guarded("rede", &SettingsActivity::buildNetwork);
    guarded("console", &SettingsActivity::buildConsole);
    guarded("sono", &SettingsActivity::buildSleep);
    guarded("atualizacoes", &SettingsActivity::buildUpdates);
    guarded("home", &SettingsActivity::buildHome);
    guarded("info", &SettingsActivity::buildInfo);
    sysapp::log("ajustes: secoes ok");

    scroll->setContentView(list);
    root->addView(scroll);

    // Rodape com dicas.
    auto* band = new brls::Box(brls::Axis::ROW);
    band->setHeight(72);
    band->setPadding(0, 64, 0, 64);
    band->setBackgroundColor(BAND);
    band->setAlignItems(brls::AlignItems::CENTER);
    band->setJustifyContent(brls::JustifyContent::FLEX_END);
    auto hint = [band](const std::string& key, const std::string& text, bool first)
    {
        auto* icon = new ButtonIcon(key);
        icon->setMarginLeft(first ? 0 : 28);
        band->addView(icon);
        auto* label = makeLabel(text, TEXT_BOLD, 19, INK);
        label->setMarginLeft(10);
        band->addView(label);
    };
    hint("A", "Alterar", true);
    hint("B", "Voltar", false);
    root->addView(band);

    toastBox = new brls::Box(brls::Axis::ROW);
    toastBox->setPositionType(brls::PositionType::ABSOLUTE);
    toastBox->setPositionTop(22);
    toastBox->setPositionRight(64);
    toastBox->setPadding(14, 22, 14, 22);
    toastBox->setCornerRadius(12);
    toastBox->setBackgroundColor(INK);
    toastLabel = makeLabel("", TEXT_BOLD, 20, CREAM);
    toastBox->addView(toastLabel);
    toastBox->setVisibility(brls::Visibility::GONE);
    root->addView(toastBox);

    root->registerAction("Voltar", brls::BUTTON_B,
        [](brls::View*)
        {
            brls::Application::popActivity();
            return true;
        });
    return root;
}

// ------------------------------------------------------------------ secoes

namespace
{
template <typename Fn>
bool withSetsys(Fn fn)
{
    if (R_FAILED(setsysInitialize()))
        return false;
    bool ok = fn();
    setsysExit();
    return ok;
}

bool getFlag(Result (*getter)(bool*))
{
    bool value = false;
    withSetsys([&] { return R_SUCCEEDED(getter(&value)); });
    return value;
}

std::string languageName(u64 code)
{
    SetLanguage lang = SetLanguage_ENUS;
    if (R_FAILED(setMakeLanguage(code, &lang)))
        return std::string((const char*)&code, strnlen((const char*)&code, 8));
    static const char* names[] = { "Japones", "Ingles (EUA)", "Frances", "Alemao", "Italiano", "Espanhol",
        "Chines", "Coreano", "Holandes", "Portugues", "Russo", "Taiwanes", "Ingles (Reino Unido)",
        "Frances (Canada)", "Espanhol (America Latina)", "Chines simplificado", "Chines tradicional",
        "Portugues (Brasil)" };
    return (int)lang < (int)(sizeof names / sizeof names[0]) ? names[lang] : "?";
}

// time:s e necessario para trocar o fuso. Reabre o servico de hora com ele e volta ao normal.
Result setLocation(const TimeLocationName& name)
{
    timeExit();
    __nx_time_service_type = TimeServiceType_System;
    Result rc              = timeInitialize();
    if (R_SUCCEEDED(rc))
        rc = timeSetDeviceLocationName(&name);
    timeExit();
    __nx_time_service_type = TimeServiceType_User;
    timeInitialize();
    return rc;
}

const char* HANDHELD_PLANS[] = { "1 minuto", "3 minutos", "5 minutos", "10 minutos", "30 minutos", "Nunca" };
const char* CONSOLE_PLANS[]  = { "1 hora", "2 horas", "3 horas", "6 horas", "12 horas", "Nunca" };

SetSysSleepSettings readSleep()
{
    SetSysSleepSettings settings = {};
    withSetsys([&] { return R_SUCCEEDED(setsysGetSleepSettings(&settings)); });
    return settings;
}
} // namespace

void SettingsActivity::buildNetwork()
{
    section("Internet");
    addRow("Conexao com a internet", [] { return std::string("Abrir"); },
        [this]
        {
            if (R_FAILED(sysapp::openNetConnect()))
                toast("Conexao indisponivel agora");
        });
    addToggle(
        "Comunicacao sem fio",
        []
        {
            bool on = true;
            nifmIsWirelessCommunicationEnabled(&on);
            return on;
        },
        [this](bool on)
        {
            Result rc = nifmSetWirelessCommunicationEnabled(on);
            if (R_FAILED(rc))
            {
                char text[64];
                std::snprintf(text, sizeof text, "Sem permissao para mudar (0x%x)", (unsigned)rc);
                toast(text);
            }
        });
    addToggle(
        "Bluetooth", [] { return getFlag(setsysGetBluetoothEnableFlag); },
        [](bool on) { withSetsys([&] { return R_SUCCEEDED(setsysSetBluetoothEnableFlag(on)); }); });
    addToggle(
        "NFC (amiibo)", [] { return getFlag(setsysGetNfcEnableFlag); },
        [](bool on) { withSetsys([&] { return R_SUCCEEDED(setsysSetNfcEnableFlag(on)); }); });
}

void SettingsActivity::buildConsole()
{
    section("Console");
    addRow(
        "Apelido do console",
        []
        {
            SetSysDeviceNickName nick = {};
            withSetsys([&] { return R_SUCCEEDED(setsysGetDeviceNickname(&nick)); });
            return std::string(nick.nickname);
        },
        [this]
        {
            SetSysDeviceNickName nick = {};
            withSetsys([&] { return R_SUCCEEDED(setsysGetDeviceNickname(&nick)); });
            std::string text;
            if (!askText("Apelido do console", nick.nickname, 32, text) || text.empty())
                return;
            std::memset(&nick, 0, sizeof nick);
            std::strncpy(nick.nickname, text.c_str(), sizeof nick.nickname - 1);
            if (!withSetsys([&] { return R_SUCCEEDED(setsysSetDeviceNickname(&nick)); }))
                toast("Nao foi possivel salvar o apelido");
        });
    addRow(
        "Idioma",
        []
        {
            u64 code = 0;
            if (R_FAILED(setInitialize()))
                return std::string("-");
            setGetLanguageCode(&code);
            setExit();
            return languageName(code);
        },
        [this]
        {
            if (R_FAILED(setInitialize()))
                return;
            u64 codes[32] = {};
            s32 total     = 0;
            u64 current   = 0;
            setGetAvailableLanguageCodes(&total, codes, 32);
            setGetLanguageCode(&current);
            setExit();
            std::vector<std::string> names;
            std::vector<u64> list;
            int selected = -1;
            for (s32 i = 0; i < total; i++)
            {
                if (codes[i] == current)
                    selected = (int)list.size();
                list.push_back(codes[i]);
                names.push_back(languageName(codes[i]));
            }
            chooseOption("Idioma", names, selected,
                [this, list](int index)
                {
                    bool ok = withSetsys([&] { return R_SUCCEEDED(setsysSetLanguageCode(list[(size_t)index])); });
                    toast(ok ? "Idioma salvo. Vale para os jogos depois de reiniciar." : "Nao foi possivel trocar o idioma");
                    refresh();
                });
        });
    addRow(
        "Fuso horario",
        []
        {
            TimeLocationName name = {};
            if (R_FAILED(timeGetDeviceLocationName(&name)))
                return std::string("-");
            return std::string(name.name, strnlen(name.name, sizeof name.name));
        },
        [this]
        {
            s32 total = 0;
            if (R_FAILED(timeGetTotalLocationNameCount(&total)) || total <= 0)
            {
                toast("Lista de fusos indisponivel");
                return;
            }
            std::vector<TimeLocationName> names((size_t)total);
            s32 count = 0;
            if (R_FAILED(timeLoadLocationNameList(0, names.data(), total, &count)))
            {
                toast("Lista de fusos indisponivel");
                return;
            }
            names.resize((size_t)count);
            TimeLocationName current = {};
            timeGetDeviceLocationName(&current);
            std::vector<std::string> labels;
            int selected = -1;
            for (size_t i = 0; i < names.size(); i++)
            {
                labels.emplace_back(names[i].name, strnlen(names[i].name, sizeof names[i].name));
                if (std::strncmp(names[i].name, current.name, sizeof current.name) == 0)
                    selected = (int)i;
            }
            chooseOption("Fuso horario", labels, selected,
                [this, names](int index)
                {
                    Result rc = setLocation(names[(size_t)index]);
                    if (R_FAILED(rc))
                    {
                        char text[64];
                        std::snprintf(text, sizeof text, "Sem permissao para mudar o fuso (0x%x)", (unsigned)rc);
                        toast(text);
                    }
                    refresh();
                });
        });
}

void SettingsActivity::buildSleep()
{
    section("Suspensao automatica");
    auto apply = [this](SetSysSleepSettings settings)
    {
        bool ok = withSetsys([&] { return R_SUCCEEDED(setsysSetSleepSettings(&settings)); });
        // O am le de novo os planos (o proprio sistema conta o tempo e avisa o HOME).
        appletLoadAndApplyIdlePolicySettings();
        if (!ok)
            toast("Nao foi possivel salvar");
    };
    addRow(
        "No modo portatil",
        []
        {
            int plan = readSleep().handheld_sleep_plan;
            return std::string(plan >= 0 && plan < 6 ? HANDHELD_PLANS[plan] : "-");
        },
        [this, apply]
        {
            std::vector<std::string> names(HANDHELD_PLANS, HANDHELD_PLANS + 6);
            chooseOption("No modo portatil", names, readSleep().handheld_sleep_plan,
                [this, apply](int index)
                {
                    auto settings                = readSleep();
                    settings.handheld_sleep_plan = index;
                    apply(settings);
                    refresh();
                });
        });
    addRow(
        "Na TV",
        []
        {
            int plan = readSleep().console_sleep_plan;
            return std::string(plan >= 0 && plan < 6 ? CONSOLE_PLANS[plan] : "-");
        },
        [this, apply]
        {
            std::vector<std::string> names(CONSOLE_PLANS, CONSOLE_PLANS + 6);
            chooseOption("Na TV", names, readSleep().console_sleep_plan,
                [this, apply](int index)
                {
                    auto settings               = readSleep();
                    settings.console_sleep_plan = index;
                    apply(settings);
                    refresh();
                });
        });
}

void SettingsActivity::buildUpdates()
{
    section("Atualizacoes e dados");
    addToggle(
        "Atualizar software automaticamente", [] { return getFlag(setsysGetAutoUpdateEnableFlag); },
        [](bool on) { withSetsys([&] { return R_SUCCEEDED(setsysSetAutoUpdateEnableFlag(on)); }); });
    addToggle(
        "Baixar software automaticamente", [] { return getFlag(setsysGetAutomaticApplicationDownloadFlag); },
        [](bool on) { withSetsys([&] { return R_SUCCEEDED(setsysSetAutomaticApplicationDownloadFlag(on)); }); });
    addToggle(
        "Enviar informacoes do console", [] { return getFlag(setsysGetConsoleInformationUploadFlag); },
        [](bool on) { withSetsys([&] { return R_SUCCEEDED(setsysSetConsoleInformationUploadFlag(on)); }); });
}

void SettingsActivity::buildHome()
{
    section("Switch Home");
    auto changed = context.changed;
    addToggle(
        "Tela de bloqueio", [] { return config::getBool("lock_screen", true); },
        [](bool on) { config::setBool("lock_screen", on); });
    addToggle(
        "Sons da interface", [] { return config::getBool("sounds", true); },
        [changed](bool on)
        {
            config::setBool("sounds", on);
            if (changed)
                changed();
        });
    addToggle(
        "Musica de fundo", [] { return config::getBool("music", false); },
        [this, changed](bool on)
        {
            config::setBool("music", on);
            if (on && !config::exists(theme::file("music.wav", config::MUSIC_PATH).c_str()))
                toast("Coloque um .wav em /switch/switch-home/music.wav");
            if (changed)
                changed();
        });
    addToggle(
        "Imagem de fundo", [] { return config::getBool("background", false); },
        [this, changed](bool on)
        {
            config::setBool("background", on);
            if (on && !config::exists(config::BACKGROUND_PATH))
                toast("Coloque /switch/switch-home/background.jpg (1920x1080)");
            else
                toast("Reabra o HOME para aplicar");
            if (changed)
                changed();
        });
    if (context.isDark && context.toggleTheme)
    {
        auto isDark = context.isDark;
        auto toggle = context.toggleTheme;
        addRow("Tema", [isDark] { return std::string(isDark() ? "Escuro" : "Claro"); },
            [this, toggle, isDark]
            {
                bool before = isDark();
                toggle();
                toast(isDark() == before ? "O pacote de tema ativo define claro ou escuro" : "Tema aplicado");
            });
    }

    addToggle(
        "Tela no PC pelo USB", [] { return config::getBool("usb_view", false); },
        [this, changed](bool on)
        {
            config::setBool("usb_view", on);
            if (on)
                toast("Abra tools/usb-viewer no PC. Homebrews abertos pelo Switch Home liberam o USB sozinhos");
            if (changed)
                changed();
        });

    addRow(
        "Conquistas (Greeny)",
        []
        {
            if (!greeny::installed())
                return std::string("Nao instalado");
            return std::string(greeny::enabled() ? "Ligado" : "Desligado");
        },
        [this]
        {
            if (!greeny::installed())
            {
                toast("Instale o Greeny: github.com/JhondyDario/Greeny");
                return;
            }
            bool on = !greeny::enabled();
            greeny::setEnabled(on);
            if (on)
                toast("Conquistas no destaque e no botao +. Achievements by Greeny");
        });

    addRow("Pacote de tema",
        [] {
            std::string name = theme::active();
            return name.empty() ? std::string("nenhum") : name;
        },
        [this, changed, themeChanged = context.themeChanged]
        {
            auto packs = theme::list();
            if (packs.empty())
            {
                toast("Crie um tema no editor e copie para /switch/switch-home/themes/");
                return;
            }
            std::vector<std::string> names = { "Nenhum" };
            std::string current            = theme::active();
            int selected                   = 0;
            for (size_t i = 0; i < packs.size(); i++)
            {
                names.push_back(packs[i]);
                if (packs[i] == current)
                    selected = (int)i + 1;
            }
            chooseOption("Pacote de tema", names, selected,
                [this, packs, changed, themeChanged](int index)
                {
                    theme::setActive(index == 0 ? "" : packs[(size_t)index - 1]);
                    if (themeChanged)
                        themeChanged(); // cores do pacote na hora
                    refresh();
                    if (changed)
                        changed(); // sons do pacote na hora
                    toast("Cores aplicadas. Fundo e icones do pacote: reabra o HOME");
                });
        });

    addRow("Tamanho dos cartoes",
        [] { return std::string(config::get("card_size") == "compact" ? "Compacto" : "Normal"); },
        [this]
        {
            int current = config::get("card_size") == "compact" ? 1 : 0;
            chooseOption("Tamanho dos cartoes", { "Normal", "Compacto (mais jogos na tela)" }, current,
                [this](int index)
                {
                    config::set("card_size", index == 1 ? "compact" : "normal");
                    refresh();
                    toast("Reabra o HOME para aplicar");
                });
        });

    auto hosts = context.hosts;
    addRow(
        "Jogo base para homebrew",
        [hosts]
        {
            uint64_t id = config::getU64("host_game", 0);
            if (!id)
                return std::string(hosts.empty() ? "nenhum jogo" : "automatico");
            for (auto& host : hosts)
                if (host.second == id)
                    return host.first;
            return std::string("automatico");
        },
        [this, hosts]
        {
            if (hosts.empty())
            {
                toast("Instale um jogo para abrir homebrew com memoria total");
                return;
            }
            std::vector<std::string> names = { "Automatico (primeiro jogo)" };
            uint64_t current               = config::getU64("host_game", 0);
            int selected                   = 0;
            for (size_t i = 0; i < hosts.size(); i++)
            {
                names.push_back(hosts[i].first);
                if (hosts[i].second == current)
                    selected = (int)i + 1;
            }
            chooseOption("Jogo base para homebrew", names, selected,
                [this, hosts](int index)
                {
                    config::setU64("host_game", index == 0 ? 0 : hosts[(size_t)index - 1].second);
                    refresh();
                });
        });
}

void SettingsActivity::buildInfo()
{
    section("Informacoes");
    std::string serial = "-", firmware = "-", atmosphere = "-", storage = "SysNAND";
    withSetsys(
        [&]
        {
            SetSysSerialNumber number = {};
            if (R_SUCCEEDED(setsysGetSerialNumber(&number)) && number.number[0])
                serial = number.number;
            SetSysFirmwareVersion version = {};
            if (R_SUCCEEDED(setsysGetFirmwareVersion(&version)))
                firmware = version.display_version;
            return true;
        });
    if (R_SUCCEEDED(splInitialize()))
    {
        u64 packed = 0;
        if (R_SUCCEEDED(splGetConfig((SplConfigItem)65000, &packed)))
        {
            char text[32];
            std::snprintf(text, sizeof text, "%u.%u.%u", (unsigned)((packed >> 56) & 0xFF),
                (unsigned)((packed >> 48) & 0xFF), (unsigned)((packed >> 40) & 0xFF));
            atmosphere = text;
        }
        u64 emummc = 0;
        if (R_SUCCEEDED(splGetConfig((SplConfigItem)65007, &emummc)) && emummc)
            storage = "emuMMC";
        splExit();
    }
    std::string mac = "-";
    if (R_SUCCEEDED(setcalInitialize()))
    {
        SetCalMacAddress address = {};
        if (R_SUCCEEDED(setcalGetWirelessLanMacAddress(&address)))
        {
            char text[24];
            std::snprintf(text, sizeof text, "%02X:%02X:%02X:%02X:%02X:%02X", address.addr[0], address.addr[1],
                address.addr[2], address.addr[3], address.addr[4], address.addr[5]);
            mac = text;
        }
        setcalExit();
    }

    auto fixed = [](const std::string& value) { return [value] { return value; }; };
    addRow("Versao do sistema", fixed(firmware), nullptr);
    addRow("Atmosphere", fixed(atmosphere + "  (" + storage + ")"), nullptr);
    addRow("Switch Home", fixed(std::string("versao ") + updater::currentVersion()), nullptr);
    addRow("Numero de serie", fixed(serial), nullptr);
    addRow("Endereco MAC", fixed(mac), nullptr);
    addRow(
        "Endereco IP",
        []
        {
            u32 addr = 0;
            if (R_FAILED(nifmGetCurrentIpAddress(&addr)) || !addr)
                return std::string("-");
            char text[20];
            std::snprintf(text, sizeof text, "%u.%u.%u.%u", addr & 0xFF, (addr >> 8) & 0xFF, (addr >> 16) & 0xFF,
                (addr >> 24) & 0xFF);
            return std::string(text);
        },
        nullptr);
}
