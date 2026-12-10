// Sistema > Em segundo plano: sysmodules de terceiros, RAM, parar/iniciar e boot2.flag.

#include "background_activity.hpp"
#include "i18n.hpp"
#include "settings_activity.hpp"
#include "ui.hpp"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <switch.h>
#include <unistd.h>

using namespace ui;

namespace
{
const char* CONTENTS = "sdmc:/atmosphere/contents";

const uint64_t SWITCH_HOME_ID = 0x0100000000001000ULL;
const uint64_t SYS_PATCH_ID   = 0x420000000000000BULL;

NVGcolor green() { return nvgRGB(0x5b, 0xd0, 0x8a); }
NVGcolor amber() { return nvgRGB(0xe8, 0xb0, 0x4a); }
NVGcolor redText() { return nvgRGB(0xff, 0x8a, 0x7a); }

bool exists(const std::string& path)
{
    struct stat st;
    return ::stat(path.c_str(), &st) == 0;
}

std::string idText(uint64_t id)
{
    char text[24];
    std::snprintf(text, sizeof text, "%016llX", (unsigned long long)id);
    return text;
}

std::string moduleDir(uint64_t id)
{
    char text[64];
    std::snprintf(text, sizeof text, "%s/%016llX", CONTENTS, (unsigned long long)id);
    return text;
}

std::string readSmallFile(const std::string& path)
{
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file)
        return "";
    char buffer[4096];
    size_t read = std::fread(buffer, 1, sizeof buffer, file);
    std::fclose(file);
    return std::string(buffer, read);
}

// Leitura minima de toolbox.json: so precisamos de "name" e "requires_reboot".
std::string jsonString(const std::string& text, const std::string& key)
{
    size_t at = text.find("\"" + key + "\"");
    if (at == std::string::npos)
        return "";
    at = text.find(':', at);
    if (at == std::string::npos)
        return "";
    size_t open = text.find('"', at);
    if (open == std::string::npos)
        return "";
    size_t close = text.find('"', open + 1);
    if (close == std::string::npos)
        return "";
    return text.substr(open + 1, close - open - 1);
}

bool jsonTrue(const std::string& text, const std::string& key)
{
    size_t at = text.find("\"" + key + "\"");
    if (at == std::string::npos)
        return false;
    at = text.find(':', at);
    if (at == std::string::npos)
        return false;
    at = text.find_first_not_of(" \t\r\n", at + 1);
    return at != std::string::npos && text.compare(at, 4, "true") == 0;
}

bool isHexId(const char* name)
{
    if (std::strlen(name) != 16)
        return false;
    for (int i = 0; i < 16; i++)
        if (!std::isxdigit((unsigned char)name[i]))
            return false;
    return true;
}

// Pastas em /atmosphere/contents que sao modulos de segundo plano.
std::vector<BackgroundModule> scanModules()
{
    std::vector<BackgroundModule> list;
    DIR* dir = opendir(CONTENTS);
    if (!dir)
        return list;
    while (dirent* entry = readdir(dir))
    {
        if (!isHexId(entry->d_name))
            continue;
        uint64_t id     = std::strtoull(entry->d_name, nullptr, 16);
        std::string base = std::string(CONTENTS) + "/" + entry->d_name;
        if (!exists(base + "/exefs.nsp"))
            continue; // sem executavel: mod de jogo ou so dados
        // Jogos e apps (mods de exefs de jogo) nao sao segundo plano.
        if (id >= 0x0100000000010000ULL && id < 0x0200000000000000ULL)
            continue;
        std::string toolbox = readSmallFile(base + "/toolbox.json");
        // Faixa de programas do proprio Switch: so aparece se for de terceiros (tem toolbox)
        // ou se for o Switch Home (substitui o qlaunch).
        if (id < 0x0100000000010000ULL && id >= 0x0100000000000000ULL && toolbox.empty() && id != SWITCH_HOME_ID)
            continue;

        BackgroundModule module;
        module.id             = id;
        module.name           = jsonString(toolbox, "name");
        module.requiresReboot = jsonTrue(toolbox, "requires_reboot");
        if (id == SWITCH_HOME_ID)
            module.name = "Switch Home";
        else if (id == 0x430000000000000BULL && module.name.empty())
            module.name = "sys-botbase";
        if (module.name.empty())
            module.name = idText(id);

        switch (id)
        {
        case SWITCH_HOME_ID:
            module.protectedRo = true;
            module.note        = tr("esta HOME");
            module.warning     = tr("Protegido: e o proprio HOME. Aqui so da para ver.");
            break;
        case SYS_PATCH_ID:
            module.protectedRo = true;
            module.warning     = tr("Protegido: sem ele os jogos instalados por voce nao abrem. Aqui so da para ver.");
            break;
        case 0x420000000000000EULL:
            module.warning = tr("Parar corta o FTP (acesso ao cartao pela rede) ate iniciar de novo.");
            break;
        case 0x430000000000000BULL:
            module.warning = tr("Parar corta o controle remoto pelo PC ate iniciar de novo.");
            break;
        case 0x420000000007E51AULL:
            module.note    = "Ultrahand";
            module.warning = tr("Parar desliga o Ultrahand ate reiniciar ou iniciar de novo aqui.");
            break;
        case 0x010000000000BD00ULL:
            module.warning = tr("Desligar desconecta os controles de outras marcas.");
            break;
        default:
            break;
        }
        list.push_back(module);
    }
    closedir(dir);
    return list;
}

// RAM usada por um processo: pede o handle ao pm do Atmosphere (AtmosphereGetProcessInfo).
uint64_t processRam(uint64_t pid)
{
    struct
    {
        NcmProgramLocation loc;
        u8 status[0x10];
    } out = {};
    Handle handle = INVALID_HANDLE;
    Result rc     = serviceDispatchInOut(pmdmntGetServiceSession(), 65000, pid, out,
            .out_handle_attrs = { SfOutHandleAttr_HipcCopy }, .out_handles = &handle, );
    if (R_FAILED(rc))
        return 0;
    u64 used = 0;
    svcGetInfo(&used, InfoType_UsedMemorySize, handle, 0);
    svcCloseHandle(handle);
    return used;
}

std::string formatMb(uint64_t bytes)
{
    char text[32];
    double mb = (double)bytes / (1024.0 * 1024.0);
    if (mb < 10)
        std::snprintf(text, sizeof text, "%.1f MB", mb);
    else
        std::snprintf(text, sizeof text, "%.0f MB", mb);
    std::string value = text;
    if (!i18n::english())
        std::replace(value.begin(), value.end(), '.', ',');
    return value;
}

// Linha da lista que avisa quando recebe o foco (para atualizar o painel da direita).
class ModuleRow : public brls::Box
{
  public:
    ModuleRow()
        : brls::Box(brls::Axis::ROW)
    {
    }
    std::function<void()> onFocus;
    void onFocusGained() override
    {
        brls::Box::onFocusGained();
        if (onFocus)
            onFocus();
    }
};

class Dot : public brls::View
{
  public:
    Dot() { setDimensions(12, 12); }
    NVGcolor color = MUTED;
    bool glow      = false;
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        float cx = x + width / 2, cy = y + height / 2;
        if (glow)
        {
            NVGpaint paint = nvgRadialGradient(vg, cx, cy, 4, 12, nvgRGBAf(color.r, color.g, color.b, 0.45f),
                nvgRGBAf(color.r, color.g, color.b, 0));
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, 12);
            nvgFillPaint(vg, paint);
            nvgFill(vg);
        }
        nvgBeginPath(vg);
        nvgCircle(vg, cx, cy, width / 2);
        nvgFillColor(vg, a(color));
        nvgFill(vg);
    }
};

// Barra de memoria do pool de sistema: outros processos, modulos listados e livre.
class MemBar : public brls::View
{
  public:
    explicit MemBar(BackgroundActivity* owner)
        : owner(owner)
    {
        setHeight(12);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, height / 2);
        nvgFillColor(vg, a(SURFACE));
        nvgFill(vg);
        if (!owner->memTotal)
            return;
        uint64_t modules = std::min(owner->memModules, owner->memUsed);
        float other      = width * (float)(owner->memUsed - modules) / (float)owner->memTotal;
        float mods       = width * (float)modules / (float)owner->memTotal;
        nvgSave(vg);
        nvgIntersectScissor(vg, x, y, width, height);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, other + mods + height, height, height / 2);
        nvgFillColor(vg, a(MUTED));
        nvgFill(vg);
        nvgBeginPath(vg);
        nvgRect(vg, x + other, y, mods, height);
        nvgFillColor(vg, a(green()));
        nvgFill(vg);
        // corta a sobra do arredondamento depois da parte usada
        nvgBeginPath(vg);
        nvgRect(vg, x + other + mods, y, height, height);
        nvgFillColor(vg, a(SURFACE));
        nvgFill(vg);
        nvgRestore(vg);
    }

  private:
    BackgroundActivity* owner;
};

brls::Box* makeAction(const std::string& key, brls::Label** text, brls::Label** side)
{
    auto* box = new brls::Box(brls::Axis::ROW);
    box->setPadding(12, 16, 12, 16);
    box->setMarginTop(10);
    box->setCornerRadius(12);
    box->setBackgroundColor(SURFACE);
    box->setAlignItems(brls::AlignItems::CENTER);
    box->addView(new ButtonIcon(key));
    *text = makeLabel("", TEXT_BOLD, 18, INK);
    (*text)->setMarginLeft(12);
    (*text)->setGrow(1);
    box->addView(*text);
    *side = makeLabel("", TEXT, 16, MUTED);
    (*side)->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    box->addView(*side);
    return box;
}

brls::Box* makeStatBox(const std::string& key, brls::Label** value)
{
    auto* box = new brls::Box(brls::Axis::COLUMN);
    box->setGrow(1);
    box->setWidth(1);
    box->setPadding(12, 14, 12, 14);
    box->setCornerRadius(12);
    box->setBackgroundColor(SURFACE);
    box->addView(makeLabel(key, TEXT, 16, MUTED));
    *value = makeLabel("-", TEXT_BOLD, 24, INK);
    (*value)->setMarginTop(2);
    box->addView(*value);
    return box;
}
} // namespace

BackgroundActivity::BackgroundActivity()
{
    pmdmntInitialize();
    pmshellInitialize();
}

BackgroundActivity::~BackgroundActivity()
{
    timer.stop();
    brls::cancelDelay(toastDelay);
    pmshellExit();
    pmdmntExit();
}

void BackgroundActivity::toast(const std::string& text)
{
    if (!toastBox)
        return;
    toastLabel->setText(text);
    toastBox->setVisibility(brls::Visibility::VISIBLE);
    brls::cancelDelay(toastDelay);
    auto* box  = toastBox;
    toastDelay = brls::delay(2600, [box] { box->setVisibility(brls::Visibility::GONE); });
}

void BackgroundActivity::refresh(bool readFlags)
{
    memModules = 0;
    for (auto& module : modules)
    {
        u64 pid        = 0;
        module.running = R_SUCCEEDED(pmdmntGetProcessId(&pid, module.id));
        module.ram     = module.running ? processRam(pid) : 0;
        // boot2.flag so muda pelo X desta tela: le no SD ao abrir, no X e no Y,
        // nao a cada 2 s.
        if (readFlags)
            module.boot = exists(moduleDir(module.id) + "/flags/boot2.flag");
        if (module.running && module.id != SWITCH_HOME_ID) // o HOME fica no pool de applets
            memModules += module.ram;
    }
    u64 total = 0, used = 0;
    if (R_SUCCEEDED(svcGetSystemInfo(&total, SystemInfoType_TotalPhysicalMemorySize, INVALID_HANDLE,
            PhysicalMemorySystemInfo_System))
        && R_SUCCEEDED(svcGetSystemInfo(&used, SystemInfoType_UsedPhysicalMemorySize, INVALID_HANDLE,
            PhysicalMemorySystemInfo_System)))
    {
        memTotal = total;
        memUsed  = used;
    }
    updateRows();
    updateDetail();
}

void BackgroundActivity::updateRows()
{
    int running = 0;
    for (size_t i = 0; i < modules.size() && i < rows.size(); i++)
    {
        auto& module = modules[i];
        auto& views  = rows[i];
        if (module.running && module.id != SWITCH_HOME_ID)
            running++;
        auto* dot  = static_cast<Dot*>(views.dot);
        dot->color = module.running ? green() : MUTED;
        dot->glow  = module.running;
        views.ram->setText(module.running ? (module.ram ? formatMb(module.ram) : std::string("-")) : std::string(tr("parado")));
        views.ram->setTextColor(module.running ? INK : MUTED);
        if (module.id == SWITCH_HOME_ID)
        {
            views.bootText->setText("HOME");
            views.bootText->setTextColor(MUTED);
            views.bootPill->setBackgroundColor(SURFACE);
        }
        else
        {
            views.bootText->setText(module.boot ? "BOOT ON" : "BOOT OFF");
            views.bootText->setTextColor(module.boot ? green() : MUTED);
            NVGcolor g = green();
            views.bootPill->setBackgroundColor(module.boot ? nvgRGBAf(g.r, g.g, g.b, 0.14f) : SURFACE);
        }
    }
    if (memLabel)
    {
        if (memTotal)
            memLabel->setText(i18n::format(tr("%s livres de %s"), formatMb(memTotal - std::min(memUsed, memTotal)).c_str(), formatMb(memTotal).c_str()));
        else
            memLabel->setText("-");
        char keys[96];
        std::snprintf(keys, sizeof keys, tr("cinza: sistema    verde: modulos (%d)    escuro: livre"), running);
        memKeys->setText(keys);
    }
}

void BackgroundActivity::updateDetail()
{
    if (modules.empty() || !title)
        return;
    auto& module = modules[std::min(focused, modules.size() - 1)];
    std::string state = module.running ? tr("RODANDO") : tr("PARADO");
    if (module.protectedRo)
        state = std::string(tr("PROTEGIDO")) + "  -  " + state;
    eyebrow->setText(spaced(state));
    eyebrow->setTextColor(module.protectedRo ? amber() : (module.running ? green() : MUTED));
    title->setText(upper(module.name));
    idLabel->setText(idText(module.id) + (module.note.empty() ? "" : "  -  " + module.note));
    ramValue->setText(module.running ? (module.ram ? formatMb(module.ram) : std::string("-")) : std::string("0 MB"));
    bootValue->setText(module.id == SWITCH_HOME_ID ? std::string("HOME") : (module.boot ? tr("Sim") : tr("Nao")));

    std::string warning = module.warning;
    if (module.requiresReboot && !module.protectedRo)
        warning = std::string(tr("So liga ou desliga reiniciando o console: mude o boot (X) e reinicie."))
            + (module.warning.empty() ? std::string() : " " + module.warning);
    warnLabel->setText(warning);
    warnLabel->setVisibility(warning.empty() ? brls::Visibility::GONE : brls::Visibility::VISIBLE);

    bool canRun = !module.protectedRo && !module.requiresReboot;
    actA->setVisibility(canRun ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
    actAText->setText(module.running ? tr("Parar agora") : tr("Iniciar agora"));
    actAText->setTextColor(module.running ? redText() : INK);
    actASide->setText(module.running && module.ram ? i18n::format(tr("libera ~%s"), formatMb(module.ram).c_str()) : "");
    actX->setVisibility(module.protectedRo ? brls::Visibility::GONE : brls::Visibility::VISIBLE);
    actXText->setText(module.boot ? tr("Nao iniciar no boot") : tr("Iniciar no boot"));
    hintAText->setText(module.protectedRo ? tr("Protegido") : (!canRun ? tr("Reiniciar p/ mudar") : (module.running ? tr("Parar") : tr("Iniciar"))));
}

void BackgroundActivity::toggleRun(size_t index)
{
    if (index >= modules.size())
        return;
    auto module = modules[index];
    if (module.protectedRo)
    {
        toast(tr("Protegido: o Atmosphere/HOME precisa dele"));
        return;
    }
    if (module.requiresReboot)
    {
        toast(tr("Esse modulo so muda reiniciando o console"));
        return;
    }
    auto run = [this, module]
    {
        Result rc;
        if (module.running)
            rc = pmshellTerminateProgram(module.id);
        else
        {
            NcmProgramLocation loc = {};
            loc.program_id         = module.id;
            loc.storageID          = NcmStorageId_None;
            u64 pid                = 0;
            rc                     = pmshellLaunchProgram(0, &loc, &pid);
        }
        if (R_FAILED(rc))
        {
            char text[96];
            std::snprintf(text, sizeof text, module.running ? tr("Nao foi possivel parar %s (0x%x)") : tr("Nao foi possivel iniciar %s (0x%x)"),
                module.name.c_str(), (unsigned)rc);
            toast(text);
        }
        else
            toast(i18n::format(module.running ? tr("%s parado") : tr("%s iniciado"), module.name.c_str()));
        refresh();
    };
    if (module.running && !module.warning.empty())
        chooseOption(i18n::format(tr("Parar %s?"), module.name.c_str()), { tr("Parar"), tr("Cancelar") }, 1,
            [run](int choice)
            {
                if (choice == 0)
                    run();
            });
    else
        run();
}

void BackgroundActivity::toggleBoot(size_t index)
{
    if (index >= modules.size())
        return;
    auto& module = modules[index];
    if (module.protectedRo)
    {
        toast(tr("Protegido: o Atmosphere/HOME precisa dele"));
        return;
    }
    std::string flags = moduleDir(module.id) + "/flags";
    std::string flag  = flags + "/boot2.flag";
    bool ok;
    if (exists(flag))
        ok = ::remove(flag.c_str()) == 0;
    else
    {
        ::mkdir(flags.c_str(), 0777);
        FILE* file = std::fopen(flag.c_str(), "wb");
        ok         = file != nullptr;
        if (file)
            std::fclose(file);
    }
    if (!ok)
        toast(tr("Nao foi possivel mudar o boot"));
    else
        toast(i18n::format(exists(flag) ? tr("%s: inicia no proximo boot") : tr("%s: nao inicia mais no boot"), module.name.c_str()));
    refresh();
}

brls::View* BackgroundActivity::createContentView()
{
    modules = scanModules();
    refresh(); // estado inicial para ordenar: rodando primeiro, depois por nome
    std::stable_sort(modules.begin(), modules.end(),
        [](const BackgroundModule& l, const BackgroundModule& r)
        {
            if (l.running != r.running)
                return l.running;
            if (l.protectedRo != r.protectedRo)
                return !l.protectedRo;
            return upper(l.name) < upper(r.name);
        });

    auto* root = new brls::Box(brls::Axis::COLUMN);
    root->setDimensions(1280, 720);
    root->setBackgroundColor(CREAM);

    // Cabecalho: titulo e memoria do sistema.
    auto* top = new brls::Box(brls::Axis::ROW);
    top->setHeight(132);
    top->setPadding(28, 64, 0, 64);
    top->setAlignItems(brls::AlignItems::FLEX_START);
    top->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    auto* heading = new brls::Box(brls::Axis::COLUMN);
    heading->addView(makeLabel(spaced(tr("Sistema")), TEXT_BOLD, 16, MUTED));
    auto* h2 = makeLabel(tr("EM SEGUNDO PLANO"), DISPLAY_BOLD, 58, INK);
    h2->setMarginTop(4);
    heading->addView(h2);
    top->addView(heading);

    auto* mem = new brls::Box(brls::Axis::COLUMN);
    mem->setWidth(520);
    mem->setMarginTop(14);
    auto* memLine = new brls::Box(brls::Axis::ROW);
    memLine->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    memLine->addView(makeLabel(tr("Memoria do sistema"), TEXT, 16, MUTED));
    memLabel = makeLabel("-", TEXT_BOLD, 16, INK);
    memLabel->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    memLine->addView(memLabel);
    mem->addView(memLine);
    memBar = new MemBar(this);
    memBar->setMarginTop(8);
    mem->addView(memBar);
    memKeys = makeLabel("", TEXT, 16, MUTED);
    memKeys->setMarginTop(8);
    mem->addView(memKeys);
    top->addView(mem);
    root->addView(top);

    // Corpo: lista a esquerda, detalhe a direita.
    auto* body = new brls::Box(brls::Axis::ROW);
    body->setGrow(1);
    body->setPadding(0, 64, 22, 64);

    auto* scroll = new brls::ScrollingFrame();
    scroll->setWidth(700);
    // CENTERED + patch do borealis: cada toque anda um item e a lista rola so o
    // necessario. O NATURAL rolava por quadro enquanto o botao estava apertado
    // e pulava dois itens perto da borda.
    scroll->setScrollingBehavior(brls::ScrollingBehavior::CENTERED);
    auto* list = new brls::Box(brls::Axis::COLUMN);
    // Direita maior: a barra de rolagem fica em x = 700 - 14 - 4 (dentro do frame);
    // as linhas terminam 10 px antes dela.
    list->setPadding(6, 28, 6, 8);
    rows.clear();
    for (size_t i = 0; i < modules.size(); i++)
    {
        auto& module = modules[i];
        auto* row    = new ModuleRow();
        row->setHeight(52);
        row->setPadding(0, 20, 0, 20);
        row->setMarginBottom(8);
        row->setCornerRadius(12);
        row->setBackgroundColor(BAND);
        row->setAlignItems(brls::AlignItems::CENTER);
        row->setFocusable(true);
        row->setHighlightCornerRadius(14);
        row->setHideHighlightBackground(true);

        RowViews views;
        views.row = row;
        auto* dot = new Dot();
        views.dot = dot;
        row->addView(dot);
        views.name = makeLabel(module.name, TEXT_BOLD, 20, module.protectedRo ? MUTED : INK);
        views.name->setMarginLeft(16);
        row->addView(views.name);
        std::string small = module.protectedRo ? std::string(tr("protegido")) : module.note;
        auto* note        = makeLabel(small, TEXT, 16, module.protectedRo ? amber() : MUTED);
        note->setMarginLeft(10);
        note->setGrow(1);
        row->addView(note);
        views.ram = makeLabel("", TEXT_BOLD, 18, INK);
        views.ram->setWidth(100);
        views.ram->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
        row->addView(views.ram);
        views.bootPill = new brls::Box(brls::Axis::ROW);
        views.bootPill->setWidth(92);
        views.bootPill->setMarginLeft(16);
        views.bootPill->setPadding(5, 0, 5, 0);
        views.bootPill->setCornerRadius(99);
        views.bootPill->setJustifyContent(brls::JustifyContent::CENTER);
        views.bootText = makeLabel("", TEXT_BOLD, 16, MUTED);
        views.bootPill->addView(views.bootText);
        row->addView(views.bootPill);

        row->onFocus = [this, i]
        {
            focused = i;
            updateDetail();
        };
        row->registerClickAction(
            [this, i](brls::View*)
            {
                toggleRun(i);
                return true;
            });
        row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
        list->addView(row);
        rows.push_back(views);
    }
    if (modules.empty())
        list->addView(makeLabel(tr("Nenhum modulo de terceiros em /atmosphere/contents."), TEXT, 18, MUTED));
    scroll->setContentView(list);
    body->addView(scroll);

    auto* detail = new brls::Box(brls::Axis::COLUMN);
    detail->setGrow(1);
    detail->setMarginLeft(28);
    detail->setPadding(26, 28, 22, 28);
    detail->setCornerRadius(16);
    detail->setBackgroundColor(BAND);
    eyebrow = makeLabel("", TEXT_BOLD, 16, MUTED);
    detail->addView(eyebrow);
    title = makeLabel("", DISPLAY_BOLD, 46, INK);
    title->setMarginTop(6);
    detail->addView(title);
    idLabel = makeLabel("", TEXT, 16, MUTED);
    idLabel->setMarginTop(6);
    detail->addView(idLabel);
    auto* stats = new brls::Box(brls::Axis::ROW);
    stats->setMarginTop(20);
    auto* ramBox = makeStatBox(tr("RAM em uso"), &ramValue);
    stats->addView(ramBox);
    auto* bootBox = makeStatBox(tr("Inicia no boot"), &bootValue);
    bootBox->setMarginLeft(12);
    stats->addView(bootBox);
    detail->addView(stats);
    warnLabel = makeLabel("", TEXT_BOLD, 15, amber());
    warnLabel->setSingleLine(false);
    warnLabel->setMarginTop(16);
    detail->addView(warnLabel);
    auto* spacer = new brls::Box();
    spacer->setGrow(1);
    detail->addView(spacer);
    actA = makeAction("A", &actAText, &actASide);
    detail->addView(actA);
    brls::Label* xSide = nullptr;
    actX = makeAction("X", &actXText, &xSide);
    xSide->setText(tr("vale no proximo boot"));
    detail->addView(actX);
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
        item->setMarginLeft(first ? 0 : 28);
        band->addView(item);
        return label;
    };
    hintAText = hint("A", tr("Parar"), true);
    hint("X", tr("Boot on/off"), false);
    hint("Y", i18n::english() ? "Refresh" : "Atualizar", false); // "Atualizar" no resto da HOME e "Update"
    hint("B", tr("Voltar"), false);
    auto* auto2 = makeLabel(tr("Atualiza a cada 2 s"), TEXT_BOLD, 16, MUTED);
    auto2->setGrow(1);
    auto2->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    band->addView(auto2);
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

    root->registerAction(tr("Boot"), brls::BUTTON_X,
        [this](brls::View*)
        {
            toggleBoot(focused);
            return true;
        });
    root->registerAction(i18n::english() ? "Refresh" : "Atualizar", brls::BUTTON_Y,
        [this](brls::View*)
        {
            refresh();
            toast(tr("Atualizado"));
            return true;
        });
    root->registerAction(tr("Voltar"), brls::BUTTON_B,
        [](brls::View*)
        {
            brls::Application::popActivity();
            return true;
        });

    updateRows();
    updateDetail();
    timer.setCallback([this] {
        auto stack = brls::Application::getActivitiesStack();
        if (stack.empty() || stack.back() != this)
            return;
        refresh(false);
    });
    timer.start(2000);
    return root;
}
