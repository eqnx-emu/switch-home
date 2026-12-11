// Painel rapido (botao -): gaveta a direita sobre a HOME com Wi-Fi, brilho, volume,
// atalhos de sistema e um resumo do sys-clk que abre a tela Desempenho.

#include "home_activity.hpp"
#include "performance_activity.hpp"
#include "sysclk.hpp"
#include "system_applet.hpp"
#include "theme.hpp"
#include "ui.hpp"
#include "i18n.hpp"

#include <algorithm>
#include <array>
#include <cstdio>
#include <memory>
#include <switch.h>

using namespace ui;

namespace
{
// Gaveta translucida que fecha os servicos ao sair da pilha.
class PanelActivity : public brls::Activity
{
  public:
    PanelActivity(brls::View* view, std::function<void()> done)
        : brls::Activity(view)
        , done(std::move(done))
    {
    }
    ~PanelActivity() override
    {
        if (done)
            done();
    }
    bool isTranslucent() override { return true; }

  private:
    std::function<void()> done;
};

// Barra de ajuste (brilho, volume): trilho, parte cheia e bolinha.
class SliderBar : public brls::View
{
  public:
    explicit SliderBar(const float* value)
        : value(value)
    {
        setHeight(18);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        float cy = y + height / 2;
        float r  = 8;
        float w  = width - 2 * r;
        float v  = std::clamp(*value, 0.0f, 1.0f);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x + r, cy - 4, w, 8, 4);
        nvgFillColor(vg, a(SURFACE));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x + r, cy - 4, w * v, 8, 4);
        nvgFillColor(vg, a(INK));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgCircle(vg, x + r + w * v, cy, r);
        nvgFillColor(vg, a(INK));
        nvgFill(vg);
    }

  private:
    const float* value;
};

struct PanelState
{
    bool lbl = false, aud = false;
    bool lblDirty    = false; // so grava o brilho se algo mudou (evita escrita a cada fechar)
    float brightness = 0.5f;
    bool autoBright  = false;
    AudioTarget target = AudioTarget_Speaker;
    s32 volMin = 0, volMax = 15, vol = 0;
    float volFrac = 0;
};

std::string percent(float value)
{
    char text[16];
    std::snprintf(text, sizeof text, "%d%%", (int)(value * 100 + 0.5f));
    return text;
}

std::string mhzShort(uint32_t hz)
{
    char text[16];
    uint32_t tenth = (hz % 1000000) / 100000;
    if (tenth)
        std::snprintf(text, sizeof text, i18n::english() ? "%u.%u" : "%u,%u", (unsigned)(hz / 1000000), (unsigned)tenth);
    else
        std::snprintf(text, sizeof text, "%u", (unsigned)(hz / 1000000));
    return text;
}
} // namespace

void HomeActivity::openPerformance()
{
    uint64_t id = sysapp::appRunning() ? sysapp::runningProgramId() : 0;
    std::string name;
    std::string homebrew = id ? sysapp::runningHomebrew() : std::string();
    if (!homebrew.empty())
    {
        // Homebrew roda no id do jogo hospedeiro: gravar perfil mudaria aquele jogo. So temporario.
        id = 0;
        size_t slash = homebrew.find_last_of('/');
        name         = slash == std::string::npos ? homebrew : homebrew.substr(slash + 1);
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".nro") == 0)
            name.resize(name.size() - 4);
    }
    else
        for (auto& game : games)
            if (game.programId == id)
            {
                name = game.title;
                break;
            }
    perfCache.clear(); // o perfil pode mudar nesta tela: o selo DESEMPENHO rele depois
    brls::Application::pushActivity(new PerformanceActivity(id, name));
}

void HomeActivity::openQuickPanel()
{
    if (quickPanelOpen)
        return;
    quickPanelOpen = true;

    auto state = std::make_shared<PanelState>();
    state->lbl = R_SUCCEEDED(lblInitialize());
    if (state->lbl)
    {
        lblGetCurrentBrightnessSetting(&state->brightness);
        lblIsAutoBrightnessControlEnabled(&state->autoBright);
    }
    state->aud = R_SUCCEEDED(audctlInitialize());
    if (state->aud)
    {
        audctlGetActiveOutputTarget(&state->target);
        if (state->target == AudioTarget_Invalid)
            state->target = AudioTarget_Speaker;
        audctlGetTargetVolumeMin(&state->volMin);
        audctlGetTargetVolumeMax(&state->volMax);
        if (R_FAILED(audctlGetTargetVolume(&state->vol, state->target)) || state->volMax <= state->volMin)
        {
            audctlExit();
            state->aud = false;
        }
        else
            state->volFrac = (float)(state->vol - state->volMin) / (float)(state->volMax - state->volMin);
    }

    auto* backdrop = new brls::Box(brls::Axis::ROW);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 150));
    backdrop->setJustifyContent(brls::JustifyContent::FLEX_END);

    auto* drawer = new brls::Box(brls::Axis::COLUMN);
    drawer->setWidth(470);
    drawer->setPadding(30, 30, 22, 30);
    drawer->setBackgroundColor(CREAM);

    // Cabecalho com bateria.
    auto* head = new brls::Box(brls::Axis::ROW);
    head->setAlignItems(brls::AlignItems::CENTER);
    head->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    head->addView(makeLabel(tr("PAINEL RAPIDO"), DISPLAY_BOLD, 36, INK));
    std::string battery = "-";
    u32 charge          = 0;
    if (psmReady && R_SUCCEEDED(psmGetBatteryChargePercentage(&charge)))
    {
        PsmChargerType charger = PsmChargerType_Unconnected;
        psmGetChargerType(&charger);
        battery = std::to_string(charge) + "%" + (charger != PsmChargerType_Unconnected ? tr("  carregando") : "");
    }
    auto* batteryLabel = makeLabel(battery, TEXT_BOLD, 18, INK);
    batteryLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    head->addView(batteryLabel);
    drawer->addView(head);

    // Fecha a gaveta e so entao roda a acao (outra tela ou descanso).
    auto closeThen = [this](std::function<void()> action)
    {
        quickPanelOpen = false;
        brls::Application::popActivity(brls::TransitionAnimation::NONE, action);
    };

    struct TileViews
    {
        brls::Box* box;
        brls::Label* title;
        brls::Label* sub;
    };
    auto makeQuickTile = [](const std::string& title, const std::string& sub)
    {
        TileViews views;
        views.box = new brls::Box(brls::Axis::COLUMN);
        views.box->setGrow(1);
        views.box->setWidth(1);
        views.box->setHeight(88);
        views.box->setPadding(12, 14, 12, 14);
        views.box->setCornerRadius(14);
        views.box->setBackgroundColor(SURFACE);
        views.box->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        views.box->setFocusable(true);
        views.box->setHighlightPadding(4); // foco fora do bloco: ligado, o fundo e INK como a borda
        views.box->setHighlightCornerRadius(18);
        views.box->setHideHighlightBackground(true);
        views.title = makeLabel(tr(title), TEXT_BOLD, 18, INK);
        views.sub   = makeLabel(tr(sub), TEXT, 16, MUTED);
        views.box->addView(views.title);
        views.box->addView(views.sub);
        views.box->addGestureRecognizer(new brls::TapGestureRecognizer(views.box));
        return views;
    };
    auto paintToggle = [](const TileViews& views, bool on, const std::string& sub)
    {
        views.box->setBackgroundColor(on ? INK : SURFACE);
        views.title->setTextColor(on ? CREAM : INK);
        views.sub->setTextColor(on ? CREAM : MUTED);
        views.sub->setText(tr(sub));
    };

    // Wi-Fi.
    auto wifi     = makeQuickTile("Wi-Fi", "");
    auto readWifi = []
    {
        bool on = true;
        nifmIsWirelessCommunicationEnabled(&on);
        return on;
    };
    bool wifiOn = readWifi();
    paintToggle(wifi, wifiOn, wifiOn ? "ligado" : "desligado");
    wifi.box->registerClickAction(
        [wifi, readWifi, paintToggle](brls::View*)
        {
            bool on   = readWifi();
            Result rc = nifmSetWirelessCommunicationEnabled(!on);
            bool now  = readWifi();
            paintToggle(wifi, now, R_FAILED(rc) ? "sem permissao" : (now ? "ligado" : "desligado"));
            return true;
        });

    // Brilho automatico.
    auto autoTile = makeQuickTile("Brilho auto", "");
    paintToggle(autoTile, state->autoBright, state->lbl ? (state->autoBright ? "ligado" : "desligado") : "indisponivel");
    autoTile.box->registerClickAction(
        [autoTile, state, paintToggle](brls::View*)
        {
            if (!state->lbl)
                return true;
            Result rc = state->autoBright ? lblDisableAutoBrightnessControl() : lblEnableAutoBrightnessControl();
            if (R_SUCCEEDED(rc))
                state->lblDirty = true;
            lblIsAutoBrightnessControlEnabled(&state->autoBright);
            paintToggle(autoTile, state->autoBright,
                R_FAILED(rc) ? "sem permissao" : (state->autoBright ? "ligado" : "desligado"));
            return true;
        });

    auto controls = makeQuickTile("Controles", "parear e ordem");
    controls.box->registerClickAction(
        [this, closeThen](brls::View*)
        {
            closeThen([this] { openControllers(); });
            return true;
        });
    auto sleep = makeQuickTile("Descansar", "modo de espera");
    sleep.box->registerClickAction(
        [this, closeThen](brls::View*)
        {
            closeThen([this] { doSleep(); });
            return true;
        });
    auto power = makeQuickTile("Energia", "desligar, reiniciar");
    power.box->registerClickAction(
        [this, closeThen](brls::View*)
        {
            closeThen([this] { openPowerMenu(); });
            return true;
        });
    auto settings = makeQuickTile("Ajustes", "console e HOME");
    settings.box->registerClickAction(
        [this, closeThen](brls::View*)
        {
            closeThen([this] { openSettings(); });
            return true;
        });

    TileViews grid[6] = { wifi, autoTile, controls, sleep, power, settings };
    for (int r = 0; r < 2; r++)
    {
        auto* row = new brls::Box(brls::Axis::ROW);
        row->setMarginTop(r == 0 ? 22 : 10);
        for (int c = 0; c < 3; c++)
        {
            auto* box = grid[r * 3 + c].box;
            if (c)
                box->setMarginLeft(10);
            row->addView(box);
        }
        drawer->addView(row);
    }
    // Ajustes deslizantes (esquerda/direita, segurando repete).
    auto makeSlider = [drawer](const std::string& name, const float* value, brls::Label** valueLabel)
    {
        auto* box = new brls::Box(brls::Axis::COLUMN);
        box->setMarginTop(14);
        box->setPadding(12, 16, 12, 16);
        box->setCornerRadius(14);
        box->setBackgroundColor(BAND);
        box->setFocusable(true);
        box->setHighlightCornerRadius(16);
        box->setHideHighlightBackground(true);
        auto* line = new brls::Box(brls::Axis::ROW);
        line->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        line->addView(makeLabel(tr(name), TEXT_BOLD, 18, INK));
        *valueLabel = makeLabel("", TEXT_BOLD, 18, INK);
        (*valueLabel)->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
        line->addView(*valueLabel);
        box->addView(line);
        auto* bar = new SliderBar(value);
        bar->setMarginTop(8);
        box->addView(bar);
        drawer->addView(box);
        return box;
    };

    brls::Label* brightValue = nullptr;
    auto* brightBox          = makeSlider("Brilho", &state->brightness, &brightValue);
    brightValue->setText(state->lbl ? percent(state->brightness) : std::string(tr("indisponivel")));
    auto changeBright = [state, brightValue](float delta)
    {
        if (!state->lbl)
            return;
        state->brightness = std::clamp(state->brightness + delta, 0.0f, 1.0f);
        lblSetCurrentBrightnessSetting(state->brightness);
        state->lblDirty = true;
        brightValue->setText(percent(state->brightness));
    };
    brightBox->registerAction("", brls::BUTTON_NAV_LEFT,
        [changeBright](brls::View*)
        {
            changeBright(-0.05f);
            return true;
        },
        true, true);
    brightBox->registerAction("", brls::BUTTON_NAV_RIGHT,
        [changeBright](brls::View*)
        {
            changeBright(+0.05f);
            return true;
        },
        true, true);

    brls::Label* volValue = nullptr;
    auto* volBox          = makeSlider("Volume", &state->volFrac, &volValue);
    volValue->setText(state->aud ? percent(state->volFrac) : std::string(tr("indisponivel")));
    auto changeVol = [state, volValue](int delta)
    {
        if (!state->aud)
            return;
        s32 next = std::clamp(state->vol + delta, state->volMin, state->volMax);
        if (R_FAILED(audctlSetTargetVolume(state->target, next)))
            return;
        state->vol = next;
        state->volFrac = (float)(state->vol - state->volMin) / (float)(state->volMax - state->volMin);
        volValue->setText(percent(state->volFrac));
    };
    volBox->registerAction("", brls::BUTTON_NAV_LEFT,
        [changeVol](brls::View*)
        {
            changeVol(-1);
            return true;
        },
        true, true);
    volBox->registerAction("", brls::BUTTON_NAV_RIGHT,
        [changeVol](brls::View*)
        {
            changeVol(+1);
            return true;
        },
        true, true);

    // Tema: Claro, Escuro ou Auto, aplicado na hora. Esquerda/direita escolhe, A passa
    // para o proximo, toque no segmento escolhe direto.
    auto* themeBox = new brls::Box(brls::Axis::COLUMN);
    themeBox->setMarginTop(14);
    themeBox->setPadding(12, 16, 12, 16);
    themeBox->setCornerRadius(14);
    themeBox->setBackgroundColor(BAND);
    themeBox->setFocusable(true);
    themeBox->setHighlightCornerRadius(16);
    themeBox->setHideHighlightBackground(true);
    auto* themeLine = new brls::Box(brls::Axis::ROW);
    themeLine->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    themeLine->addView(makeLabel(tr("Tema"), TEXT_BOLD, 18, INK));
    auto* themeText = makeLabel("", TEXT_BOLD, 18, MUTED);
    themeText->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    themeLine->addView(themeText);
    themeBox->addView(themeLine);
    auto* segRow = new brls::Box(brls::Axis::ROW);
    segRow->setMarginTop(10);
    struct Segment
    {
        brls::Box* box;
        brls::Label* label;
    };
    auto segments = std::make_shared<std::array<Segment, 3>>();
    const char* segNames[3] = { "Claro", "Escuro", "Auto" }; // ordem de theme::Mode
    for (int i = 0; i < 3; i++)
    {
        auto* seg = new brls::Box(brls::Axis::ROW);
        seg->setGrow(1);
        seg->setWidth(1);
        seg->setHeight(36);
        seg->setCornerRadius(10);
        seg->setAlignItems(brls::AlignItems::CENTER);
        seg->setJustifyContent(brls::JustifyContent::CENTER);
        if (i)
            seg->setMarginLeft(6);
        auto* label = makeLabel(tr(segNames[i]), TEXT_BOLD, 16, INK);
        label->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        seg->addView(label);
        segRow->addView(seg);
        (*segments)[i] = { seg, label };
    }
    themeBox->addView(segRow);
    drawer->addView(themeBox);
    auto paintTheme = [segments, themeText]
    {
        int current = (int)theme::mode();
        for (int i = 0; i < 3; i++)
        {
            bool on = i == current;
            (*segments)[i].box->setBackgroundColor(on ? INK : SURFACE);
            (*segments)[i].label->setTextColor(on ? CREAM : INK);
        }
        std::string text;
        if (current == (int)theme::Mode::Auto)
        {
            std::string next = theme::nextChange();
            const char* now  = theme::wantDark() ? "Auto, escuro ate %s" : "Auto, claro ate %s";
            text = next.empty() ? std::string(tr("Auto")) : i18n::format(tr(now), next.c_str());
        }
        else
            text = tr(current == (int)theme::Mode::Dark ? "Escuro" : "Claro");
        themeText->setText(text);
    };
    paintTheme();
    auto setTheme = [this, paintTheme](int index)
    {
        index = std::clamp(index, 0, 2);
        if (index == (int)theme::mode())
            return;
        theme::setMode((theme::Mode)index);
        applyThemeNow(theme::wantDark());
        paintTheme(); // recolorTree ja trocou as cores; repinta o segmento escolhido
        if (darkTheme != theme::wantDark())
            showToast("O pacote de tema ativo define claro ou escuro");
    };
    themeBox->registerAction("", brls::BUTTON_NAV_LEFT,
        [setTheme](brls::View*)
        {
            setTheme((int)theme::mode() - 1);
            return true;
        },
        true);
    themeBox->registerAction("", brls::BUTTON_NAV_RIGHT,
        [setTheme](brls::View*)
        {
            setTheme((int)theme::mode() + 1);
            return true;
        },
        true);
    themeBox->registerClickAction(
        [setTheme](brls::View*)
        {
            setTheme(((int)theme::mode() + 1) % 3);
            return true;
        });
    for (int i = 0; i < 3; i++)
        (*segments)[i].box->addGestureRecognizer(new brls::TapGestureRecognizer(
            [setTheme, i](brls::TapGestureStatus status, brls::Sound*)
            {
                if (status.state == brls::GestureState::END)
                    setTheme(i);
            }));

    // Resumo do sys-clk: abre a tela Desempenho.
    std::string perfText = tr("sys-clk desligado");
    if (sysclk::open())
    {
        sysclk::Context ctx {};
        if (sysclk::getContext(ctx))
        {
            char text[96];
            std::snprintf(text, sizeof text, "CPU %s  GPU %s  Mem %s MHz  -  %u C",
                mhzShort(ctx.realFreqs[0] ? ctx.realFreqs[0] : ctx.freqs[0]).c_str(),
                mhzShort(ctx.realFreqs[1] ? ctx.realFreqs[1] : ctx.freqs[1]).c_str(),
                mhzShort(ctx.realFreqs[2] ? ctx.realFreqs[2] : ctx.freqs[2]).c_str(), (unsigned)(ctx.temps[0] / 1000));
            perfText = text;
        }
        sysclk::close();
    }
    auto* perf = new brls::Box(brls::Axis::COLUMN);
    perf->setMarginTop(14);
    perf->setPadding(14, 16, 14, 16);
    perf->setCornerRadius(14);
    perf->setBackgroundColor(SURFACE);
    perf->setFocusable(true);
    perf->setHighlightCornerRadius(16);
    perf->setHideHighlightBackground(true);
    perf->addView(makeLabel(tr("Desempenho"), TEXT_BOLD, 19, INK));
    auto* perfSub = makeLabel(perfText, TEXT, 16, MUTED);
    perfSub->setMarginTop(4);
    perf->addView(perfSub);
    perf->registerClickAction(
        [this, closeThen](brls::View*)
        {
            closeThen([this] { openPerformance(); });
            return true;
        });
    perf->addGestureRecognizer(new brls::TapGestureRecognizer(perf));
    drawer->addView(perf);

    auto* spacer = new brls::Box();
    spacer->setGrow(1);
    drawer->addView(spacer);

    auto* hints = new brls::Box(brls::Axis::ROW);
    hints->setAlignItems(brls::AlignItems::CENTER);
    auto hint = [hints](const std::string& key, const std::string& text, bool first)
    {
        auto* label = makeLabel(tr(text), TEXT_BOLD, 16, INK);
        auto* item  = touchHint(key, label, 8);
        item->setMarginLeft(first ? 0 : 20);
        hints->addView(item);
    };
    hint("A", "Usar", true);
    hint("<>", "Ajustar", false);
    hint("B", "Fechar", false);
    drawer->addView(hints);

    backdrop->addView(drawer);

    auto close = [this](brls::View*)
    {
        quickPanelOpen = false;
        brls::Application::popActivity();
        return true;
    };
    backdrop->registerAction(tr("Fechar"), brls::BUTTON_B, close);
    backdrop->registerAction(tr("Fechar"), brls::BUTTON_BACK, close, true);

    auto* activity = new PanelActivity(backdrop,
        [this, state]
        {
            quickPanelOpen = false;
            if (state->lbl)
            {
                if (state->lblDirty)
                    lblSaveCurrentSetting(); // o brilho escolhido continua depois de reiniciar
                lblExit();
            }
            if (state->aud)
                audctlExit();
        });
    brls::Application::pushActivity(activity);
    brls::Application::giveFocus(wifi.box);
}
