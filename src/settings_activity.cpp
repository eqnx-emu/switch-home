// Configuracoes do console e do Switch Home (equivalente ao menu de ajustes do uLaunch).

#include "settings_activity.hpp"
#include "config.hpp"
#include "greeny.hpp"
#include "i18n.hpp"
#include "pin.hpp"
#include "system_applet.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "updater.hpp"
#include "whats_new.hpp"

#include <algorithm>
#include <cstdio>
#include <memory>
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
    swkbdConfigSetHeaderText(&kbd, tr(header).c_str());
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
        item->addView(makeLabel(tr("atual"), TEXT, 17, MUTED));
    item->addGestureRecognizer(new brls::TapGestureRecognizer(item));
    return item;
}

// Coluna que so desenha os filhos visiveis. O Box do borealis so descarta views folha fora
// da tela; cada opcao e um Box, entao uma lista longa (uns 600 fusos) desenhava tudo em todo
// quadro e, com o heap pequeno da HOME, derrubava o processo (e o am junto, 2128-0100).
class VisibleColumn : public brls::Box
{
  public:
    VisibleColumn()
        : brls::Box(brls::Axis::COLUMN)
    {
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        // Faixa visivel = intersecao vertical dos ancestrais (nao depende do filho).
        float visTop = -1e9f, visBottom = 1e9f;
        for (brls::Box* bounds = getParent(); bounds != nullptr; bounds = bounds->getParent())
        {
            float top, right, bottom, left;
            bounds->getCullingBounds(&top, &right, &bottom, &left);
            visTop    = std::max(visTop, top);
            visBottom = std::min(visBottom, bottom);
        }
        for (brls::View* child : getChildren())
        {
            float childTop = child->getY();
            if (childTop > visBottom)
                break; // coluna ordenada: o resto esta abaixo
            if (childTop + child->getHeight() >= visTop)
                child->frame(ctx);
        }
    }
};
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
    panel->addView(makeLabel(tr(title), DISPLAY_BOLD, 40, INK));

    auto* scroll = new brls::ScrollingFrame();
    scroll->setMarginTop(16);
    scroll->setGrow(1);
    scroll->setShrink(1);
    scroll->setScrollingBehavior(brls::ScrollingBehavior::CENTERED); // 1 toque = 1 opcao
    scroll->setHeight((float)std::min<size_t>(options.size(), 7) * 64);
    auto* content = new VisibleColumn();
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
    backdrop->registerAction(tr("Voltar"), brls::BUTTON_B,
        [](brls::View*)
        {
            brls::Application::popActivity();
            return true;
        });

    brls::Application::pushActivity(new OverlayActivity(backdrop));
    // A rolagem NATURAL devolve o foco ao primeiro item visivel se o focado estiver fora da
    // area: rola antes ate o atual, deixando-o no meio (o clamp cuida das bordas).
    if (focus)
    {
        scroll->setContentOffsetY(focus->getLocalY() + focus->getHeight() / 2 - scroll->getHeight() / 2, false);
        brls::Application::giveFocus(focus);
    }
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
    toastLabel->setText(tr(text));
    toastBox->setVisibility(brls::Visibility::VISIBLE);
    brls::cancelDelay(toastDelay);
    auto* box  = toastBox;
    toastDelay = brls::delay(2600, [box] { box->setVisibility(brls::Visibility::GONE); });
}

void SettingsActivity::section(const std::string& title)
{
    auto* label = makeLabel(spaced(tr(title)), TEXT_BOLD, 16, MUTED);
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
    row->addView(makeLabel(tr(title), TEXT_BOLD, 21, INK));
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

// get devolve 1 (ligado), 0 (desligado) ou -1 (nao deu para ler). Sem leitura nao alterna
// as cegas: um erro de leitura viraria "ligar" sem o usuario saber o estado real.
void SettingsActivity::addToggle(const std::string& title, std::function<int()> get, std::function<void(bool)> set)
{
    addRow(
        title,
        [get]
        {
            int value = get();
            return value < 0 ? std::string("?") : value ? std::string(tr("Ligado")) : std::string(tr("Desligado"));
        },
        [this, get, set]
        {
            int value = get();
            if (value < 0)
            {
                toast("Nao foi possivel ler essa configuracao");
                return;
            }
            set(value == 0);
        });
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
    top->addView(makeLabel(tr("CONFIGURACOES"), DISPLAY, 44, INK));
    root->addView(top);

    auto* scroll = new brls::ScrollingFrame();
    scroll->setGrow(1);
    // Cada toque no direcional troca 1 item e a lista rola so o necessario. No modo
    // padrao (NATURAL) o toque perto da borda so rolava a lista sem trocar o item.
    scroll->setScrollingBehavior(brls::ScrollingBehavior::CENTERED);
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
        list->addView(makeLabel(i18n::format(tr("Erro ao montar %s"), name), TEXT, 18, MUTED));
    };
    guarded("rede", &SettingsActivity::buildNetwork);
    guarded("console", &SettingsActivity::buildConsole);
    guarded("sono", &SettingsActivity::buildSleep);
    guarded("atualizacoes", &SettingsActivity::buildUpdates);
    guarded("bloqueio", &SettingsActivity::buildLock);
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
        auto* label = makeLabel(tr(text), TEXT_BOLD, 19, INK);
        auto* item  = touchHint(key, label, 10);
        item->setMarginLeft(first ? 0 : 28);
        band->addView(item);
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

    root->registerAction(tr("Voltar"), brls::BUTTON_B,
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

int getFlag(Result (*getter)(bool*))
{
    bool value = false;
    if (!withSetsys([&] { return R_SUCCEEDED(getter(&value)); }))
        return -1;
    return value ? 1 : 0;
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
    return (int)lang < (int)(sizeof names / sizeof names[0]) ? std::string(tr(names[lang])) : std::string("?");
}

// time:s e necessario para trocar o fuso. Abre uma sessao propria dele em vez de fechar e
// reabrir o servico global de hora (que o relogio e outras threads usam ao mesmo tempo).
// time:s cmd 3 = GetTimeZoneService; ITimeZoneService cmd 1 = SetDeviceLocationName.
Result setLocation(const TimeLocationName& name)
{
    Service timeSrv;
    Result rc = smGetService(&timeSrv, "time:s");
    if (R_FAILED(rc))
        return rc;
    Service zoneSrv;
    rc = serviceDispatch(&timeSrv, 3, .out_num_objects = 1, .out_objects = &zoneSrv);
    if (R_SUCCEEDED(rc))
    {
        rc = serviceDispatchIn(&zoneSrv, 1, name);
        serviceClose(&zoneSrv);
    }
    serviceClose(&timeSrv);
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
    addRow("Conexao com a internet", [] { return std::string(tr("Abrir")); },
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
            if (R_FAILED(nifmIsWirelessCommunicationEnabled(&on)))
                return -1;
            return on ? 1 : 0;
        },
        [this](bool on)
        {
            Result rc = nifmSetWirelessCommunicationEnabled(on);
            if (R_FAILED(rc))
            {
                char text[64];
                std::snprintf(text, sizeof text, tr("Sem permissao para mudar (0x%x)"), (unsigned)rc);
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
            // Le em partes: o servico pode devolver menos nomes por chamada do que o pedido.
            std::vector<TimeLocationName> names;
            names.reserve((size_t)total);
            TimeLocationName chunk[64];
            while ((s32)names.size() < total)
            {
                s32 count = 0;
                s32 want  = std::min<s32>(64, total - (s32)names.size());
                if (R_FAILED(timeLoadLocationNameList((u32)names.size(), chunk, want, &count)) || count <= 0)
                    break;
                count = std::min(count, want);
                names.insert(names.end(), chunk, chunk + count);
            }
            sysapp::log("fuso: total=%d lidos=%d", (int)total, (int)names.size());
            if (names.empty())
            {
                toast("Lista de fusos indisponivel");
                return;
            }
            std::sort(names.begin(), names.end(),
                [](const TimeLocationName& a, const TimeLocationName& b)
                { return std::strncmp(a.name, b.name, sizeof a.name) < 0; });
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
            auto usedMb = []
            {
                u64 used = 0;
                svcGetInfo(&used, InfoType_UsedMemorySize, CUR_PROCESS_HANDLE, 0);
                return (unsigned long long)(used >> 20);
            };
            sysapp::log("fuso: memoria antes da lista %lluMB", usedMb());
            brls::delay(1000, [usedMb] { sysapp::log("fuso: memoria 1s depois %lluMB", usedMb()); });
            chooseOption("Fuso horario", labels, selected,
                [this, names](int index)
                {
                    Result rc = setLocation(names[(size_t)index]);
                    if (R_FAILED(rc))
                    {
                        char text[64];
                        std::snprintf(text, sizeof text, tr("Sem permissao para mudar o fuso (0x%x)"), (unsigned)rc);
                        toast(text);
                    }
                    refresh();
                });
        });
    addToggle(
        "Modo portatil mesmo na base", [] { return config::getBool("always_handheld", false); },
        [this](bool on)
        {
            Result rc = sysapp::setAlwaysHandheld(on);
            if (R_FAILED(rc))
            {
                char text[64];
                std::snprintf(text, sizeof text, tr("Nao foi possivel mudar (0x%x)"), (unsigned)rc);
                toast(text);
                return;
            }
            config::setBool("always_handheld", on);
            toast(on ? "Na base, a imagem fica na tela do console" : "Na base, a imagem vai para a TV");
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
            return std::string(plan >= 0 && plan < 6 ? tr(HANDHELD_PLANS[plan]) : "-");
        },
        [this, apply]
        {
            std::vector<std::string> names;
            for (const char* plan : HANDHELD_PLANS)
                names.push_back(tr(plan));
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
            return std::string(plan >= 0 && plan < 6 ? tr(CONSOLE_PLANS[plan]) : "-");
        },
        [this, apply]
        {
            std::vector<std::string> names;
            for (const char* plan : CONSOLE_PLANS)
                names.push_back(tr(plan));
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

void SettingsActivity::buildLock()
{
    section("Bloqueio");
    // Tela de bloqueio desligada tambem desliga o PIN: com PIN, pede o PIN antes.
    addToggle(
        "Tela de bloqueio", [] { return config::getBool("lock_screen", true) ? 1 : 0; },
        [this](bool on)
        {
            if (on || !pin::isSet())
            {
                config::setBool("lock_screen", on);
                return;
            }
            brls::Application::pushActivity(new pin::PinPromptActivity(pin::PinPad::Mode::Check, "BLOQUEIO",
                "Para desligar a tela de bloqueio",
                [this](bool ok, const std::string&)
                {
                    if (!ok)
                        return;
                    config::setBool("lock_screen", false);
                    refresh();
                    toast("Tela de bloqueio desligada. O PIN fica salvo.");
                }));
        });

    addRow(
        "PIN",
        []
        {
            if (!pin::isSet())
                return std::string(tr("Definir PIN"));
            return i18n::format(tr("Ligado (%d numeros)"), pin::length());
        },
        [this]
        {
            auto create = [this]
            {
                brls::Application::pushActivity(new pin::PinPromptActivity(pin::PinPad::Mode::Create, "DEFINIR PIN",
                    "4 a 8 numeros. OK para continuar.",
                    [this](bool ok, const std::string& digits)
                    {
                        if (!ok)
                            return;
                        pin::save(digits);
                        config::setBool("lock_screen", true);
                        sysapp::log("pin: definido (%d numeros)", (int)digits.size());
                        refresh();
                        toast("PIN salvo. Vale na proxima vez que a tela bloquear.");
                    }));
            };
            if (!pin::isSet())
            {
                create();
                return;
            }
            chooseOption("PIN", { tr("Trocar o PIN"), tr("Tirar o PIN") }, 0,
                [this, create](int choice)
                {
                    brls::sync(
                        [this, create, choice]
                        {
                            brls::Application::pushActivity(new pin::PinPromptActivity(pin::PinPad::Mode::Check,
                                "PIN ATUAL", choice == 0 ? "Para trocar o PIN" : "Para tirar o PIN",
                                [this, create, choice](bool ok, const std::string&)
                                {
                                    if (!ok)
                                        return;
                                    if (choice == 0)
                                    {
                                        create();
                                        return;
                                    }
                                    pin::clear();
                                    sysapp::log("pin: removido");
                                    refresh();
                                    toast("PIN removido");
                                }));
                        });
                });
        });

    addToggle(
        "Pedir PIN tambem ao abrir os Ajustes", [] { return pin::askInSettings() ? 1 : 0; },
        [this](bool on)
        {
            if (on && !pin::isSet())
            {
                toast("Defina um PIN primeiro");
                return;
            }
            pin::setAskInSettings(on);
        });

    // Uma linha so: texto de varias linhas na lista dos Ajustes era medido com largura 0
    // no primeiro layout (quebra letra a letra) e a altura enorme ficava no cache,
    // abrindo um buraco de varias telas antes da secao Switch Home.
    auto* note = makeLabel(tr("Esqueceu o PIN? Apague a linha lock_pin em /switch/switch-home/config.ini pelo PC ou FTP "
                           "e reinicie o console."),
        TEXT, 16, MUTED);
    note->setMarginTop(4);
    list->addView(note);
}

void SettingsActivity::buildHome()
{
    section("Switch Home");
    auto changed = context.changed;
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
    // Ultima captura do Album do jogo atras do destaque (lido pela HOME a cada foco).
    addToggle(
        "Capturas no destaque", [] { return config::getBool("hero_capture", true); },
        [this, changed](bool on)
        {
            config::setBool("hero_capture", on);
            toast(on ? "A ultima captura do jogo aparece no destaque" : "Destaque sem capturas");
            if (changed)
                changed();
        });
    addToggle(
        "Captura na tela de bloqueio", [] { return config::getBool("lock_capture", true); },
        [this](bool on)
        {
            config::setBool("lock_capture", on);
            toast(on ? "A ultima captura aparece na tela de bloqueio" : "Tela de bloqueio sem capturas");
        });
    if (context.isDark && context.themeChanged)
    {
        auto isDark   = context.isDark;
        auto applied  = context.themeChanged;
        auto hourRows = std::make_shared<std::vector<brls::View*>>();
        // Horarios so aparecem no Automatico (view GONE nao recebe foco).
        auto showHours = [hourRows]
        {
            bool on = theme::mode() == theme::Mode::Auto;
            for (auto* row : *hourRows)
                row->setVisibility(on ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
        };
        auto hourText = [](int hour)
        {
            char text[8];
            std::snprintf(text, sizeof text, "%02d:00", hour);
            return std::string(text);
        };
        addRow("Tema",
            []
            {
                theme::Mode mode = theme::mode();
                if (mode == theme::Mode::Auto)
                    return std::string(tr(theme::wantDark() ? "Automatico (escuro agora)" : "Automatico (claro agora)"));
                return std::string(tr(mode == theme::Mode::Dark ? "Escuro" : "Claro"));
            },
            [this, isDark, applied, showHours]
            {
                // Ordem igual a theme::Mode (Light, Dark, Auto).
                std::vector<std::string> names = { tr("Claro"), tr("Escuro"), tr("Automatico (por horario)") };
                chooseOption("Tema", names, (int)theme::mode(),
                    [this, isDark, applied, showHours](int index)
                    {
                        theme::setMode((theme::Mode)index);
                        applied();
                        toast(isDark() != theme::wantDark() ? "O pacote de tema ativo define claro ou escuro" : "Tema aplicado");
                        showHours();
                        refresh();
                    });
            });
        for (bool light : { true, false })
        {
            const char* title = light ? "Claro a partir de" : "Escuro a partir de";
            addRow(title, [light, hourText] { return hourText(light ? theme::lightHour() : theme::darkHour()); },
                [this, light, title, applied, hourText]
                {
                    std::vector<std::string> hours;
                    for (int hour = 0; hour < 24; hour++)
                        hours.push_back(hourText(hour));
                    chooseOption(title, hours, light ? theme::lightHour() : theme::darkHour(),
                        [this, light, applied](int index)
                        {
                            if (light)
                                theme::setHours(index, theme::darkHour());
                            else
                                theme::setHours(theme::lightHour(), index);
                            applied();
                            refresh();
                        });
                });
            hourRows->push_back(rows.back().value->getParent());
        }
        showHours();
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
                return std::string(tr("Nao instalado"));
            return std::string(tr(greeny::enabled() ? "Ligado" : "Desligado"));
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
            return name.empty() ? std::string(tr("nenhum")) : name;
        },
        [this, changed, themeChanged = context.themeChanged]
        {
            auto packs = theme::list();
            if (packs.empty())
            {
                toast("Crie um tema no editor e copie para /switch/switch-home/themes/");
                return;
            }
            std::vector<std::string> names = { tr("Nenhum") };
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
        [] { return std::string(tr(config::get("card_size") == "compact" ? "Compacto" : "Normal")); },
        [this]
        {
            int current = config::get("card_size") == "compact" ? 1 : 0;
            chooseOption("Tamanho dos cartoes", { tr("Normal"), tr("Compacto (mais jogos na tela)") }, current,
                [this](int index)
                {
                    config::set("card_size", index == 1 ? "compact" : "normal");
                    refresh();
                    toast("Reabra o HOME para aplicar");
                });
        });

    addRow(
        "Idioma do Switch Home",
        []
        {
            std::string value = i18n::setting();
            if (value == "pt")
                return std::string("Portugues");
            if (value == "en")
                return std::string("English");
            return std::string(tr("Automatico (idioma do console)"));
        },
        [this]
        {
            static const char* VALUES[] = { "auto", "pt", "en" };
            std::string value           = i18n::setting();
            int current                 = value == "pt" ? 1 : value == "en" ? 2 : 0;
            chooseOption(tr("Idioma do Switch Home"), { tr("Automatico (idioma do console)"), "Portugues", "English" }, current,
                [this](int index)
                {
                    i18n::setSetting(VALUES[index]);
                    refresh();
                    toast(tr("Reabra o HOME para aplicar"));
                });
        });

    auto hosts = context.hosts;
    addRow(
        "Jogo base para homebrew",
        [hosts]
        {
            uint64_t id = config::getU64("host_game", 0);
            if (!id)
                return std::string(tr(hosts.empty() ? "nenhum jogo" : "automatico"));
            for (auto& host : hosts)
                if (host.second == id)
                    return host.first;
            return std::string(tr("automatico"));
        },
        [this, hosts]
        {
            if (hosts.empty())
            {
                toast("Instale um jogo para abrir homebrew com memoria total");
                return;
            }
            std::vector<std::string> names = { tr("Automatico (primeiro jogo)") };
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
    addRow("Switch Home", fixed(i18n::format(tr("versao %s"), updater::currentVersion())), nullptr);
    addRow("Novidades", fixed(tr("Abrir")), [] { whats_new::showAll(); });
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
