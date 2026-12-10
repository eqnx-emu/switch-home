// Sistema > Desempenho (sys-clk): clocks ao vivo, temperaturas, consumo e perfil por jogo.

#include "performance_activity.hpp"
#include "i18n.hpp"
#include "ui.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>

using namespace ui;

namespace
{
NVGcolor green() { return nvgRGB(0x5b, 0xd0, 0x8a); }
NVGcolor amber() { return nvgRGB(0xe8, 0xb0, 0x4a); }

const char* MODULE_NAMES[3] = { "CPU", "GPU", "Memoria" };
const char* MODE_NAMES[3]   = { "Portatil", "Carregando", "Na base" };

// Predefinicoes so com clocks oficiais da Nintendo (os mesmos que os jogos usam),
// as combinacoes que a comunidade do sys-clk usa como seguras. Valores em kHz;
// a GPU tem um valor para portatil sem carregar e outro para carregando/na base.
struct Preset
{
    const char* name;
    const char* note;
    uint32_t cpu, gpuHandheld, gpuPowered, mem;
};
const Preset PRESETS[] = {
    { "Padrao do jogo", "o jogo decide os clocks", 0, 0, 0, 0 },
    { "Economia", "CPU 1020, GPU 307,2, Mem 1331", 1020000, 307200, 307200, 1331200 },
    { "Equilibrado", "CPU 1224, GPU 384/768, Mem 1600", 1224000, 384000, 768000, 1600000 },
    { "Maximo oficial", "CPU 1785, GPU 460,8/768, Mem 1600", 1785000, 460800, 768000, 1600000 },
};
const int PRESET_COUNT = sizeof(PRESETS) / sizeof(PRESETS[0]);

const uint32_t CPU_MIN_HZ      = 612000000;
const uint32_t GPU_HANDHELD_HZ = 460800000;

std::string profileName(uint32_t profile)
{
    switch (profile)
    {
    case sysclk::Handheld: return tr("Portatil");
    case sysclk::HandheldCharging: return tr("Carregando");
    case sysclk::HandheldChargingUSB: return tr("Carregando (USB)");
    case sysclk::HandheldChargingOfficial: return tr("Carregando (oficial)");
    case sysclk::Docked: return tr("Na base");
    default: return "-";
    }
}

std::string formatMhz(uint32_t hz)
{
    if (!hz)
        return "-";
    uint32_t mhz   = hz / 1000000;
    uint32_t tenth = (hz % 1000000) / 100000;
    char text[32];
    if (tenth)
        std::snprintf(text, sizeof text, i18n::english() ? "%u.%u MHz" : "%u,%u MHz", (unsigned)mhz, (unsigned)tenth);
    else
        std::snprintf(text, sizeof text, "%u MHz", (unsigned)mhz);
    return text;
}

// Barra de clock ao vivo: fundo e parte usada.
class FreqBar : public brls::View
{
  public:
    explicit FreqBar(const float* value)
        : value(value)
    {
        setHeight(10);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, height / 2);
        nvgFillColor(vg, a(SURFACE));
        nvgFill(vg);
        float fill = std::clamp(*value, 0.0f, 1.0f) * width;
        if (fill < height)
            return;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, fill, height, height / 2);
        nvgFillColor(vg, a(INK));
        nvgFill(vg);
    }

  private:
    const float* value;
};

brls::Box* makeStatBox(const std::string& key, brls::Label** value)
{
    auto* box = new brls::Box(brls::Axis::COLUMN);
    box->setGrow(1);
    box->setWidth(1);
    box->setPadding(10, 12, 10, 12);
    box->setCornerRadius(12);
    box->setBackgroundColor(SURFACE);
    box->addView(makeLabel(key, TEXT, 16, MUTED));
    *value = makeLabel("-", TEXT_BOLD, 22, INK);
    (*value)->setMarginTop(2);
    box->addView(*value);
    return box;
}

const uint32_t* modeMhz(const sysclk::TitleProfiles& profiles, int mode)
{
    static const int INDEX[3] = { sysclk::Handheld, sysclk::HandheldCharging, sysclk::Docked };
    return &profiles.mhz[INDEX[std::clamp(mode, 0, 2)] * sysclk::MODULES];
}
} // namespace

namespace perfprofile
{
bool anySet(const sysclk::TitleProfiles& profiles)
{
    for (uint32_t mhz : profiles.mhz)
        if (mhz)
            return true;
    return false;
}

bool modeSet(const sysclk::TitleProfiles& profiles, int mode)
{
    const uint32_t* mhz = modeMhz(profiles, mode);
    return mhz[0] || mhz[1] || mhz[2];
}

std::string presetName(const sysclk::TitleProfiles& profiles, int mode)
{
    if (!modeSet(profiles, mode))
        return tr(PRESETS[0].name);
    const uint32_t* mhz = modeMhz(profiles, mode);
    // O perfil guarda MHz inteiros (Hz / 1.000.000); as predefinicoes estao em kHz.
    for (int p = 1; p < PRESET_COUNT; p++)
    {
        const Preset& preset = PRESETS[p];
        uint32_t gpu         = mode == 0 ? preset.gpuHandheld : preset.gpuPowered;
        if (mhz[0] == preset.cpu / 1000 && mhz[1] == gpu / 1000 && mhz[2] == preset.mem / 1000)
            return tr(preset.name);
    }
    return tr("Personalizado");
}

std::string values(const sysclk::TitleProfiles& profiles, int mode)
{
    if (!modeSet(profiles, mode))
        return tr("o jogo decide");
    const uint32_t* mhz = modeMhz(profiles, mode);
    const char* NAMES[3] = { "CPU", "GPU", "Mem" };
    std::string text;
    for (int m = 0; m < sysclk::MODULES; m++)
    {
        if (!text.empty())
            text += "  \xC2\xB7  ";
        text += std::string(NAMES[m]) + " " + (mhz[m] ? std::to_string(mhz[m]) : std::string(tr("padrao")));
    }
    return text;
}

bool read(uint64_t gameId, sysclk::TitleProfiles& out)
{
    if (!gameId || !sysclk::open())
        return false;
    bool ok = sysclk::getProfiles(gameId, out);
    sysclk::close();
    return ok;
}

bool clear(uint64_t gameId)
{
    if (!gameId || !sysclk::open())
        return false;
    sysclk::TitleProfiles zero {};
    bool ok = sysclk::setProfiles(gameId, zero);
    sysclk::close();
    return ok;
}
} // namespace perfprofile

PerformanceActivity::PerformanceActivity(uint64_t gameId, const std::string& gameName, bool profileOnly)
    : gameId(gameId)
    , gameName(gameName)
    , profileOnly(profileOnly)
{
    connected = sysclk::open();
    if (connected)
    {
        for (int m = 0; m < sysclk::MODULES; m++)
            options[m] = sysclk::freqList((sysclk::Module)m);
        haveCtx = sysclk::getContext(ctx);
        if (haveCtx)
        {
            if (ctx.profile == sysclk::Docked)
                mode = 2;
            else if (ctx.profile != sysclk::Handheld)
                mode = 1;
        }
        profilesLoaded = gameId && sysclk::getProfiles(gameId, profiles);
    }
    // Sem perfil lido nao grava perfil: SetProfiles manda os 15 valores e zeraria os outros modos.
    if (!profilesLoaded)
        temporary = true;
}

PerformanceActivity::~PerformanceActivity()
{
    timer.stop();
    brls::cancelDelay(toastDelay);
    if (connected)
        sysclk::close();
}

void PerformanceActivity::toast(const std::string& text)
{
    if (!toastBox)
        return;
    toastLabel->setText(text);
    toastBox->setVisibility(brls::Visibility::VISIBLE);
    brls::cancelDelay(toastDelay);
    auto* box  = toastBox;
    toastDelay = brls::delay(2600, [box] { box->setVisibility(brls::Visibility::GONE); });
}

int PerformanceActivity::profileIndex() const
{
    static const int INDEX[3] = { sysclk::Handheld, sysclk::HandheldCharging, sysclk::Docked };
    return INDEX[mode];
}

bool PerformanceActivity::handheldCap() const
{
    if (temporary)
        return haveCtx && ctx.profile == sysclk::Handheld;
    return mode == 0;
}

std::vector<uint32_t> PerformanceActivity::choices(int module) const
{
    std::vector<uint32_t> list { 0 };
    for (uint32_t hz : options[module])
    {
        if (module == sysclk::CPU && hz < CPU_MIN_HZ)
            continue;
        if (module == sysclk::GPU && handheldCap() && hz > GPU_HANDHELD_HZ)
            continue;
        list.push_back(hz);
    }
    return list;
}

uint32_t PerformanceActivity::currentHz(int module) const
{
    if (temporary)
        return haveCtx ? ctx.overrideFreqs[module] : 0;
    uint32_t mhz = profiles.mhz[profileIndex() * sysclk::MODULES + module];
    if (!mhz)
        return 0;
    for (uint32_t hz : options[module])
        if (hz / 1000000 == mhz)
            return hz;
    return mhz * 1000000;
}

uint32_t PerformanceActivity::presetHz(int preset, int module) const
{
    const Preset& p = PRESETS[preset];
    uint32_t khz    = module == sysclk::CPU ? p.cpu
           : module == sysclk::GPU          ? (handheldCap() ? p.gpuHandheld : p.gpuPowered)
                                            : p.mem;
    if (!khz)
        return 0;
    // Maior clock aceito que nao passa do valor da predefinicao.
    auto list    = choices(module);
    uint32_t best = 0;
    for (uint32_t hz : list)
        if (hz && hz / 1000 <= khz)
            best = std::max(best, hz);
    if (!best && list.size() > 1)
        best = list[1];
    return best ? best : khz * 1000;
}

int PerformanceActivity::matchPreset() const
{
    for (int p = 0; p < PRESET_COUNT; p++)
    {
        bool same = true;
        for (int m = 0; m < sysclk::MODULES && same; m++)
            same = currentHz(m) == presetHz(p, m);
        if (same)
            return p;
    }
    return -1;
}

bool PerformanceActivity::writeValues(const uint32_t hz[3])
{
    if (!connected)
        return false;
    // Aberta pelo painel Opcoes so grava perfil: sem perfil lido nao cai no temporario.
    if (profileOnly && temporary)
    {
        toast(tr("Nao consegui ler o perfil do jogo"));
        return false;
    }
    bool ok = true;
    if (temporary)
    {
        for (int m = 0; m < sysclk::MODULES; m++)
            ok = sysclk::setOverride((sysclk::Module)m, hz[m]) && ok;
        haveCtx = sysclk::getContext(ctx);
    }
    else
    {
        sysclk::TitleProfiles next = profiles;
        // "Carregando" cobre os tres perfis de carga do sys-clk (comum, USB e oficial).
        std::vector<int> targets { profileIndex() };
        if (mode == 1)
            targets = { sysclk::HandheldCharging, sysclk::HandheldChargingUSB, sysclk::HandheldChargingOfficial };
        for (int p : targets)
            for (int m = 0; m < sysclk::MODULES; m++)
                next.mhz[p * sysclk::MODULES + m] = hz[m] / 1000000;
        ok = sysclk::setProfiles(gameId, next);
        if (!sysclk::getProfiles(gameId, profiles))
            profiles = ok ? next : profiles;
    }
    if (!ok)
        toast(tr("O sys-clk recusou a mudanca"));
    updateDetail();
    return ok;
}

void PerformanceActivity::step(int row, int dir)
{
    if (!connected)
    {
        toast(tr("sys-clk desligado"));
        return;
    }
    uint32_t hz[3];
    for (int m = 0; m < sysclk::MODULES; m++)
        hz[m] = currentHz(m);

    if (row == 0)
    {
        int current = matchPreset();
        int next    = current < 0 ? (dir > 0 ? 0 : PRESET_COUNT - 1) : (current + dir + PRESET_COUNT) % PRESET_COUNT;
        for (int m = 0; m < sysclk::MODULES; m++)
            hz[m] = presetHz(next, m);
        if (writeValues(hz))
            toast(temporary ? i18n::format(tr("%s (temporario)"), tr(PRESETS[next].name)) : std::string(tr(PRESETS[next].name)));
        return;
    }

    int module = row - 1;
    auto list  = choices(module);
    if (list.size() < 2)
    {
        toast(tr("O sys-clk nao informou os clocks"));
        return;
    }
    // Posicao atual na lista (o valor salvo pode nao estar nela: usa o mais proximo).
    size_t index = 0;
    uint64_t gap = UINT64_MAX;
    for (size_t i = 0; i < list.size(); i++)
    {
        uint64_t d = (uint64_t)std::llabs((long long)list[i] - (long long)hz[module]);
        if (d < gap)
        {
            gap   = d;
            index = i;
        }
    }
    int next = (int)index + dir;
    if (next < 0 || next >= (int)list.size())
        return;
    hz[module] = list[next];
    writeValues(hz);
}

void PerformanceActivity::restoreDefault()
{
    if (!connected)
        return;
    uint32_t zero[3] = { 0, 0, 0 };
    if (writeValues(zero))
        toast(temporary ? std::string(tr("Temporario desfeito")) : i18n::format(tr("Padrao do jogo em %s"), tr(MODE_NAMES[mode])));
}

void PerformanceActivity::toggleTarget()
{
    if (profileOnly)
    {
        toast(tr("Temporario: use o painel (-) com o jogo aberto"));
        return;
    }
    if (!profilesLoaded)
    {
        toast(tr(gameId ? "Nao consegui ler o perfil do jogo"
                        : (gameName.empty() ? "Sem jogo aberto: so o temporario" : "Homebrew: so o temporario")));
        return;
    }
    temporary = !temporary;
    updateChips();
    updateDetail();
}

void PerformanceActivity::updateChips()
{
    if (!chipRow)
        return;
    chipRow->setVisibility(temporary ? brls::Visibility::INVISIBLE : brls::Visibility::VISIBLE);
    for (int i = 0; i < 3; i++)
    {
        chips[i]->setBackgroundColor(i == mode ? INK : SURFACE);
        chipText[i]->setTextColor(i == mode ? CREAM : INK);
    }
}

void PerformanceActivity::refreshLive()
{
    if (connected)
        haveCtx = sysclk::getContext(ctx);
    if (!liveStatus)
        return;
    if (!haveCtx)
    {
        liveStatus->setText(tr(connected ? "Sem resposta do sys-clk" : "sys-clk desligado"));
        for (int m = 0; m < 3; m++)
        {
            liveValue[m]->setText("-");
            fraction[m] = 0;
            tempValue[m]->setText("-");
        }
        powerValue->setText("-");
        updateDetail();
        return;
    }
    liveStatus->setText(profileName(ctx.profile) + (ctx.enabled ? std::string() : std::string("  -  ") + tr("sys-clk pausado")));
    static const uint32_t FALLBACK_MAX[3] = { 1785000000, 768000000, 1600000000 };
    for (int m = 0; m < 3; m++)
    {
        uint32_t hz = ctx.realFreqs[m] ? ctx.realFreqs[m] : ctx.freqs[m];
        liveValue[m]->setText(formatMhz(hz));
        uint32_t max = options[m].empty() ? FALLBACK_MAX[m] : options[m].back();
        fraction[m]  = max ? (float)hz / (float)max : 0;
        char text[24];
        std::snprintf(text, sizeof text, "%u C", (unsigned)(ctx.temps[m] / 1000));
        tempValue[m]->setText(text);
    }
    char text[24];
    std::snprintf(text, sizeof text, "%+.1f W", ctx.power[0] / 1000.0);
    std::string watts = text;
    if (!i18n::english())
        std::replace(watts.begin(), watts.end(), '.', ',');
    powerValue->setText(watts);
    updateDetail();
}

void PerformanceActivity::updateDetail()
{
    if (!title)
        return;
    if (gameId)
        title->setText(upper(gameName.empty() ? std::string(tr("Jogo aberto")) : gameName));
    else
        title->setText(gameName.empty() ? std::string(tr("SEM JOGO ABERTO")) : upper(gameName));
    if (!connected)
    {
        eyebrow->setText(spaced(tr("sys-clk desligado")));
        eyebrow->setTextColor(amber());
        char text[160];
        if (sysclk::apiVersion() && sysclk::apiVersion() != 4)
            std::snprintf(text, sizeof text, tr("Versao do sys-clk nao suportada (API %u). Esta tela usa a API 4 (sys-clk 2.0)."),
                (unsigned)sysclk::apiVersion());
        else
            std::snprintf(text, sizeof text, "%s", tr("Ligue o sys-clk em Sistema > Modulos e abra esta tela de novo."));
        note->setText(text);
        for (int r = 0; r < 4; r++)
            rowValue[r]->setText("-");
        warnLabel->setVisibility(brls::Visibility::GONE);
        return;
    }

    if (profileOnly && temporary)
    {
        eyebrow->setText(spaced(tr("Perfil indisponivel")));
        eyebrow->setTextColor(amber());
        note->setText(tr("O sys-clk nao devolveu o perfil deste jogo. Feche e abra esta tela de novo."));
        for (int r = 0; r < 4; r++)
            rowValue[r]->setText("-");
        warnLabel->setVisibility(brls::Visibility::GONE);
        return;
    }
    eyebrow->setText(spaced(temporary ? std::string(tr("Temporario - ate reiniciar"))
                                      : i18n::format(tr("Perfil do jogo - %s"), tr(MODE_NAMES[mode]))));
    eyebrow->setTextColor(temporary ? amber() : green());
    note->setText(tr(temporary ? "Vale para tudo que abrir ate reiniciar o console. Y desfaz."
                               : "Salvo no sys-clk para este jogo. Vale sempre que ele abrir, mesmo depois de reiniciar."));

    int preset = matchPreset();
    rowValue[0]->setText(tr(preset >= 0 ? PRESETS[preset].name : "Personalizado"));
    rowSide[0]->setText(tr(preset >= 0 ? PRESETS[preset].note : "valores escolhidos por voce"));
    for (int m = 0; m < 3; m++)
    {
        uint32_t hz = currentHz(m);
        rowValue[m + 1]->setText(hz ? formatMhz(hz) : std::string(tr("Padrao do jogo")));
    }

    std::string warning;
    if (handheldCap())
        warning = tr("Portatil sem carregar: a GPU fica em ate 460,8 MHz.");
    if (currentHz(sysclk::CPU) > 1020000000 && (temporary ? haveCtx && ctx.profile != sysclk::Docked : mode != 2))
        warning += std::string(warning.empty() ? "" : " ") + tr("CPU acima de 1020 MHz gasta mais bateria e esquenta mais.");
    warnLabel->setText(warning);
    warnLabel->setVisibility(warning.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    if (hintXText)
        hintXText->setText(tr(temporary ? "Perfil do jogo" : "Temporario"));
}

brls::View* PerformanceActivity::createContentView()
{
    auto* root = new brls::Box(brls::Axis::COLUMN);
    root->setDimensions(1280, 720);
    root->setBackgroundColor(CREAM);

    // Cabecalho: titulo e modos (L/R).
    auto* top = new brls::Box(brls::Axis::ROW);
    top->setHeight(132);
    top->setPadding(28, 64, 0, 64);
    top->setAlignItems(brls::AlignItems::FLEX_START);
    top->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    auto* heading = new brls::Box(brls::Axis::COLUMN);
    heading->addView(makeLabel(spaced(tr("Sistema")), TEXT_BOLD, 16, MUTED));
    auto* h2 = makeLabel(tr("DESEMPENHO"), DISPLAY_BOLD, 58, INK);
    h2->setMarginTop(4);
    heading->addView(h2);
    top->addView(heading);

    chipRow = new brls::Box(brls::Axis::ROW);
    chipRow->setMarginTop(30);
    chipRow->setAlignItems(brls::AlignItems::CENTER);
    chipRow->addView(new ButtonIcon("L"));
    for (int i = 0; i < 3; i++)
    {
        chips[i] = new brls::Box(brls::Axis::ROW);
        chips[i]->setMarginLeft(10);
        chips[i]->setPadding(9, 18, 9, 18);
        chips[i]->setCornerRadius(99);
        chipText[i] = makeLabel(tr(MODE_NAMES[i]), TEXT_BOLD, 17, INK);
        chips[i]->addView(chipText[i]);
        chipRow->addView(chips[i]);
    }
    auto* rIcon = new ButtonIcon("R");
    rIcon->setMarginLeft(10);
    chipRow->addView(rIcon);
    top->addView(chipRow);
    root->addView(top);

    // Corpo: ao vivo a esquerda, perfil a direita.
    auto* body = new brls::Box(brls::Axis::ROW);
    body->setGrow(1);
    body->setPadding(0, 64, 22, 64);

    auto* live = new brls::Box(brls::Axis::COLUMN);
    live->setWidth(500);
    live->setPadding(24, 26, 22, 26);
    live->setCornerRadius(16);
    live->setBackgroundColor(BAND);
    live->addView(makeLabel(spaced(tr("Agora")), TEXT_BOLD, 16, MUTED));
    liveStatus = makeLabel("-", TEXT_BOLD, 22, INK);
    liveStatus->setMarginTop(4);
    live->addView(liveStatus);
    for (int m = 0; m < 3; m++)
    {
        auto* line = new brls::Box(brls::Axis::ROW);
        line->setMarginTop(m == 0 ? 20 : 16);
        line->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
        line->addView(makeLabel(tr(MODULE_NAMES[m]), TEXT_BOLD, 18, INK));
        liveValue[m] = makeLabel("-", TEXT_BOLD, 18, INK);
        liveValue[m]->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
        line->addView(liveValue[m]);
        live->addView(line);
        auto* bar = new FreqBar(&fraction[m]);
        bar->setMarginTop(8);
        live->addView(bar);
    }
    auto* stats = new brls::Box(brls::Axis::ROW);
    stats->setMarginTop(22);
    const char* TEMP_NAMES[3] = { "Chip", "Placa", "Carcaca" };
    for (int i = 0; i < 3; i++)
    {
        auto* box = makeStatBox(tr(TEMP_NAMES[i]), &tempValue[i]);
        if (i)
            box->setMarginLeft(10);
        stats->addView(box);
    }
    auto* powerBox = makeStatBox(tr("Bateria"), &powerValue);
    powerBox->setMarginLeft(10);
    stats->addView(powerBox);
    live->addView(stats);
    tempNote = makeLabel(tr("Atualiza a cada 1 s. Bateria: + carregando, - gastando."), TEXT, 16, MUTED);
    tempNote->setMarginTop(12);
    live->addView(tempNote);
    body->addView(live);

    auto* detail = new brls::Box(brls::Axis::COLUMN);
    detail->setGrow(1);
    detail->setMarginLeft(28);
    detail->setPadding(24, 28, 20, 28);
    detail->setCornerRadius(16);
    detail->setBackgroundColor(BAND);
    eyebrow = makeLabel("", TEXT_BOLD, 16, MUTED);
    detail->addView(eyebrow);
    title = makeLabel("", DISPLAY_BOLD, 40, INK);
    title->setSingleLine(true);
    title->setMarginTop(4);
    detail->addView(title);
    note = makeLabel("", TEXT, 16, MUTED);
    note->setSingleLine(false);
    note->setMarginTop(4);
    detail->addView(note);

    const char* ROW_NAMES[4] = { "Predefinicao", "CPU", "GPU", "Memoria" };
    for (int r = 0; r < 4; r++)
    {
        auto* row = new brls::Box(brls::Axis::ROW);
        row->setHeight(r == 0 ? 62 : 50);
        row->setMarginTop(r == 0 ? 14 : 8);
        row->setPadding(0, 18, 0, 18);
        row->setCornerRadius(12);
        row->setBackgroundColor(SURFACE);
        row->setAlignItems(brls::AlignItems::CENTER);
        row->setFocusable(true);
        row->setHighlightCornerRadius(14);
        row->setHideHighlightBackground(true);

        auto* names = new brls::Box(brls::Axis::COLUMN);
        names->setGrow(1);
        names->addView(makeLabel(tr(ROW_NAMES[r]), TEXT_BOLD, 19, INK));
        rowSide[r] = makeLabel("", TEXT, 16, MUTED);
        if (r == 0)
            names->addView(rowSide[r]);
        row->addView(names);
        row->addView(makeLabel("<", TEXT_BOLD, 20, MUTED));
        rowValue[r] = makeLabel("-", TEXT_BOLD, 19, INK);
        rowValue[r]->setWidth(170);
        rowValue[r]->setHorizontalAlign(brls::HorizontalAlign::CENTER);
        row->addView(rowValue[r]);
        row->addView(makeLabel(">", TEXT_BOLD, 20, MUTED));

        row->registerAction("", brls::BUTTON_NAV_LEFT,
            [this, r](brls::View*)
            {
                step(r, -1);
                return true;
            },
            true, true);
        row->registerAction("", brls::BUTTON_NAV_RIGHT,
            [this, r](brls::View*)
            {
                step(r, +1);
                return true;
            },
            true, true);
        row->registerClickAction(
            [this, r](brls::View*)
            {
                step(r, +1);
                return true;
            });
        row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
        rows[r] = row;
        detail->addView(row);
    }
    warnLabel = makeLabel("", TEXT_BOLD, 14, amber());
    warnLabel->setSingleLine(false);
    warnLabel->setMarginTop(12);
    detail->addView(warnLabel);
    body->addView(detail);
    root->addView(body);

    // Rodape com dicas.
    auto* band = new brls::Box(brls::Axis::ROW);
    band->setHeight(72);
    band->setPadding(0, 64, 0, 64);
    band->setBackgroundColor(BAND);
    band->setAlignItems(brls::AlignItems::CENTER);
    auto hint = [band](const std::string& key, const std::string& text, bool first)
    {
        auto* label = makeLabel(text, TEXT_BOLD, 19, INK);
        auto* item  = touchHint(key, label, 10);
        item->setMarginLeft(first ? 0 : 26);
        band->addView(item);
        return label;
    };
    hint("<>", tr("Mudar valor"), true);
    hint("L", tr("Modo"), false);
    if (!profileOnly)
        hintXText = hint("X", tr("Temporario"), false);
    // Perfil de um jogo que nao esta aberto: o painel ao vivo mostra o console agora.
    if (profileOnly && !(haveCtx && ctx.applicationId == gameId))
        tempNote->setText(tr("Mostra o console agora. O perfil vale quando o jogo abrir."));
    hint("Y", tr("Padrao"), false);
    hint("B", tr("Voltar"), false);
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

    auto changeMode = [this](int dir)
    {
        if (temporary)
        {
            toast(tr("O temporario vale em todos os modos"));
            return;
        }
        mode = (mode + dir + 3) % 3;
        updateChips();
        updateDetail();
    };
    root->registerAction(tr("Modo anterior"), brls::BUTTON_LB,
        [changeMode](brls::View*)
        {
            changeMode(-1);
            return true;
        });
    root->registerAction(tr("Proximo modo"), brls::BUTTON_RB,
        [changeMode](brls::View*)
        {
            changeMode(+1);
            return true;
        });
    root->registerAction(tr("Jogo/Temporario"), brls::BUTTON_X,
        [this](brls::View*)
        {
            toggleTarget();
            return true;
        });
    root->registerAction(tr("Padrao"), brls::BUTTON_Y,
        [this](brls::View*)
        {
            restoreDefault();
            return true;
        });
    root->registerAction(tr("Voltar"), brls::BUTTON_B,
        [](brls::View*)
        {
            brls::Application::popActivity();
            return true;
        });

    updateChips();
    refreshLive();
    // Com outra tela por cima (painel, dialogo) nao ha o que mostrar: pula os
    // IPCs ao sys-clk ate esta tela voltar ao topo.
    timer.setCallback([this] {
        auto stack = brls::Application::getActivitiesStack();
        if (stack.empty() || stack.back() != this)
            return;
        refreshLive();
    });
    timer.start(1000);
    return root;
}
