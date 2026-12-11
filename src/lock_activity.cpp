// Tela de bloqueio do Switch Home (layout B aprovado).

#include "lock_activity.hpp"
#include "config.hpp"
#include "pin.hpp"
#include "system_applet.hpp"
#include "ui.hpp"
#include "i18n.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <memory>
#include <tuple>
#include <vector>
#include <switch.h>
#include <borealis/extern/nanovg/stb_image.h> // so declaracoes (a implementacao vem do nanovg.c)

using namespace ui;

// Ultima captura do Album atras da tela: 16:9 no canto de cima a direita, do topo ate a
// faixa. Ate o meio da tela fica coberta pelo fundo do tema (relogio e usuario legiveis);
// do meio para a direita aparece aos poucos. Veus leves em cima (status) e embaixo.
class LockCapture : public brls::View
{
  public:
    explicit LockCapture(float bandHeight)
    {
        float height = 720 - bandHeight;
        setPositionType(brls::PositionType::ABSOLUTE);
        setPositionTop(0);
        setPositionRight(0);
        setDimensions(std::round(height * 16 / 9), height);
        fade.reset(0);
    }

    void show(int texture)
    {
        image = texture;
        fade.stop();
        fade.reset(0);
        fade.addStep(1, 320, brls::EasingFunction::quadraticOut);
        fade.start();
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        if (!image)
            return;
        float k = fade.getValue() * a(nvgRGBAf(1, 1, 1, 1)).a;
        if (k <= 0)
            return;
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillPaint(vg, nvgImagePattern(vg, x, y, width, height, 0, image, k));
        nvgFill(vg);

        auto tone = [k](float alpha) { return nvgRGBAf(CREAM.r, CREAM.g, CREAM.b, alpha * k); };
        auto band = [vg](float bx, float by, float bw, float bh, NVGpaint paint)
        {
            nvgBeginPath(vg);
            nvgRect(vg, bx, by, bw, bh);
            nvgFillPaint(vg, paint);
            nvgFill(vg);
        };
        // Sem antialias: bordas suavizadas de faixas vizinhas desenhavam uma linha na emenda.
        nvgShapeAntiAlias(vg, 0);
        float middle = std::max(0.0f, 640 - x), fadeEnd = std::max(middle + 1, 1000 - x);
        band(x, y, middle, height, nvgLinearGradient(vg, x, 0, x + middle, 0, tone(1), tone(1)));
        band(x + middle, y, fadeEnd - middle, height,
            nvgLinearGradient(vg, x + middle, 0, x + fadeEnd, 0, tone(1), tone(0)));
        band(x, y, width, 140, nvgLinearGradient(vg, 0, y, 0, y + 140, tone(0.85f), tone(0)));
        band(x, y + height - 128, width, 128,
            nvgLinearGradient(vg, 0, y + height - 128, 0, y + height, tone(0), tone(0.6f)));
        nvgShapeAntiAlias(vg, 1);
    }

  private:
    int image = 0;
    brls::Animatable fade;
};

// Tres bolinhas de progresso: cheias ate o numero de toques no A.
class LockDots : public brls::View
{
  public:
    LockDots() { setDimensions(14 * 3 + 12 * 2, 18); }

    void setCount(int value) { count = value; }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        for (int i = 0; i < 3; i++)
        {
            float cx = x + 7 + i * 26;
            float cy = y + height / 2;
            nvgBeginPath(vg);
            nvgCircle(vg, cx, cy, 6);
            if (i < count)
            {
                nvgFillColor(vg, a(INK));
                nvgFill(vg);
            }
            nvgStrokeColor(vg, a(INK));
            nvgStrokeWidth(vg, 2);
            nvgStroke(vg);
        }
    }

  private:
    int count = 0;
};

namespace
{
// Avatar redondo com borda (textura propria da tela) ou iniciais se nao houver foto.
class AvatarView : public brls::View
{
  public:
    AvatarView(int texture, const std::string& name)
        : texture(texture)
        , mono(initials(name))
    {
        setDimensions(56, 56);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        float r = width / 2;
        nvgBeginPath(vg);
        nvgCircle(vg, x + r, y + r, r);
        if (texture)
            nvgFillPaint(vg, nvgImagePattern(vg, x, y, width, height, 0, texture, getAlpha()));
        else
            nvgFillColor(vg, a(nvgRGB(0xc9, 0x4b, 0x8e)));
        nvgFill(vg);
        nvgStrokeColor(vg, a(INK));
        nvgStrokeWidth(vg, 3);
        nvgStroke(vg);

        if (!texture)
        {
            int face = brls::Application::getFont(DISPLAY);
            if (face != brls::FONT_INVALID)
                nvgFontFaceId(vg, face);
            nvgFontSize(vg, 24);
            nvgTextAlign(vg, NVG_ALIGN_CENTER | NVG_ALIGN_MIDDLE);
            nvgFillColor(vg, a(nvgRGB(255, 255, 255)));
            nvgText(vg, x + r, y + r + 1, mono.c_str(), nullptr);
        }
    }

  private:
    int texture;
    std::string mono;
};

// Cadeado aberto (traco), na cor do fundo, para o botao claro de toque.
class UnlockIcon : public brls::View
{
  public:
    UnlockIcon() { setDimensions(28, 28); }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        const float s = width / 24.0f;
        nvgStrokeColor(vg, a(CREAM));
        nvgStrokeWidth(vg, 2.4f * s);
        nvgLineCap(vg, NVG_ROUND);
        nvgLineJoin(vg, NVG_ROUND);
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x + 4 * s, y + 11 * s, 16 * s, 10 * s, 2 * s);
        nvgStroke(vg);
        // Alca aberta: sobe da esquerda e curva para a direita sem fechar.
        nvgBeginPath(vg);
        nvgMoveTo(vg, x + 8 * s, y + 11 * s);
        nvgLineTo(vg, x + 8 * s, y + 7 * s);
        nvgArc(vg, x + 12 * s, y + 7 * s, 4 * s, NVG_PI, NVG_PI * 1.85f, NVG_CW);
        nvgStroke(vg);
    }
};

// Preto por cima de tudo: cobre o bloqueio antes de dormir e ao voltar ao jogo.
class BlackCover : public brls::View
{
  public:
    explicit BlackCover(brls::Animatable* level) : level(level)
    {
        setPositionType(brls::PositionType::ABSOLUTE);
        setPositionTop(0);
        setPositionLeft(0);
        setDimensions(1280, 720);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        float value = level->getValue();
        if (value <= 0.0f)
            return;
        nvgBeginPath(vg);
        nvgRect(vg, x, y, width, height);
        nvgFillColor(vg, nvgRGBA(0, 0, 0, (unsigned char)(std::min(value, 1.0f) * 255)));
        nvgFill(vg);
    }

  private:
    brls::Animatable* level;
};

// Diagnostico do atraso no A: le os controles direto do HID a cada quadro (sem o
// borealis) nos primeiros segundos em que o bloqueio aparece e registra o primeiro
// A cru, com o slot. Se o A cru tambem chega tarde, o atraso e do console/controle.
class RawInputProbe : public brls::View
{
  public:
    explicit RawInputProbe(const uint64_t* shownAt) : shownAt(shownAt)
    {
        setPositionType(brls::PositionType::ABSOLUTE);
        setDimensions(1, 1);
        padInitialize(&pads[0], HidNpadIdType_Handheld);
        for (int i = 0; i < 5; i++)
            padInitialize(&pads[i + 1], (HidNpadIdType)i);
    }

    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        if (!*shownAt)
            return;
        if (*shownAt != session)
        {
            session = *shownAt;
            seenA   = false;
            firstFrame = true;
        }
        uint64_t ms = armTicksToNs(armGetSystemTick() - session) / 1000000ULL;
        if (seenA || ms > 6000)
            return;
        brls::Application::requestFrame(); // le os pads no draw: precisa de todo quadro
        char slots[96];
        int len = 0;
        for (int i = 0; i < 6; i++)
        {
            padUpdate(&pads[i]);
            if (firstFrame)
                len += std::snprintf(slots + len, sizeof slots - len, " %s%d=%x", i ? "p" : "hh", i,
                    (unsigned)pads[i].style_set);
            // Down (nao segurado) e fora do 1o quadro: um A ja apertado ao abrir, ou o
            // estado velho da sessao anterior, nao conta como "chegou cedo".
            if (!seenA && !firstFrame && (padGetButtonsDown(&pads[i]) & HidNpadButton_A))
            {
                seenA = true;
                sysapp::log("bloqueio: A cru apos %llu ms (slot %s%d)", (unsigned long long)ms,
                    i ? "p" : "hh", i ? i : 0);
            }
        }
        if (firstFrame)
        {
            sysapp::log("bloqueio: controles%s (%llu ms)", slots, (unsigned long long)ms);
            firstFrame = false;
        }
    }

  private:
    const uint64_t* shownAt;
    uint64_t session = 0;
    bool seenA       = false;
    bool firstFrame  = true;
    PadState pads[6];
};
} // namespace

LockActivity::LockActivity(LockInfo info, bool resumeAfter, std::function<void(LockActivity*)> onUnlock)
    : info(std::move(info))
    , onUnlock(std::move(onUnlock))
    , resumeAfter(resumeAfter)
{
    black.reset(0.0f);
}

LockActivity::~LockActivity()
{
    *alive = false;
    timer.stop();
    if (avatarTexture)
        nvgDeleteImage(brls::Application::getNVGContext(), avatarTexture);
    if (captureTexture)
        nvgDeleteImage(brls::Application::getNVGContext(), captureTexture);
}

void LockActivity::loadCapture()
{
    auto token = alive;
    brls::async(
        [this, token]
        {
            // Foto mais recente do Album (console e cartao), de qualquer jogo; videos ficam de fora.
            std::vector<unsigned char> jpeg;
            if (R_SUCCEEDED(capsaInitialize()))
            {
                auto newer = [](const CapsAlbumFileDateTime& x, const CapsAlbumFileDateTime& y)
                {
                    return std::tie(x.year, x.month, x.day, x.hour, x.minute, x.second, x.id)
                        > std::tie(y.year, y.month, y.day, y.hour, y.minute, y.second, y.id);
                };
                CapsAlbumFileId best {};
                u64 bestSize = 0;
                for (CapsAlbumStorage storage : { CapsAlbumStorage_Nand, CapsAlbumStorage_Sd })
                {
                    u64 count = 0;
                    if (R_FAILED(capsaGetAlbumFileCount(storage, &count)) || !count)
                        continue;
                    std::vector<CapsAlbumEntry> entries(std::min<u64>(count, 20000));
                    u64 out = 0;
                    if (R_FAILED(capsaGetAlbumFileList(storage, &out, entries.data(), entries.size())))
                        continue;
                    for (u64 i = 0; i < out && i < entries.size(); i++)
                    {
                        const CapsAlbumEntry& entry = entries[i];
                        if (entry.file_id.content != CapsAlbumFileContents_ScreenShot || !entry.size)
                            continue;
                        if (!bestSize || newer(entry.file_id.datetime, best.datetime))
                        {
                            best     = entry.file_id;
                            bestSize = entry.size;
                        }
                    }
                }
                // Uma foto do Album tem poucas centenas de KB; acima de 8 MB algo esta errado.
                if (bestSize && bestSize <= 8 * 1024 * 1024)
                {
                    jpeg.resize(bestSize);
                    u64 got = 0;
                    if (R_SUCCEEDED(capsaLoadAlbumFile(&best, &got, jpeg.data(), jpeg.size())) && got)
                        jpeg.resize(std::min<u64>(got, jpeg.size()));
                    else
                        jpeg.clear();
                }
                capsaExit();
            }
            int width = 0, height = 0;
            unsigned char* data = nullptr;
            if (!jpeg.empty())
                data = stbi_load_from_memory(jpeg.data(), (int)jpeg.size(), &width, &height, nullptr, 4);
            std::vector<unsigned char>().swap(jpeg);
            std::shared_ptr<unsigned char> pixels(data, [](unsigned char* p) { if (p) stbi_image_free(p); });
            // 1280x720 -> 640x360, como no destaque da HOME: metade fica coberta pelo degrade.
            int smallW = 0, smallH = 0;
            if (unsigned char* small = shrinkRGBA(data, width, height, 640, smallW, smallH))
            {
                pixels.reset(small, [](unsigned char* p) { std::free(p); });
                width  = smallW;
                height = smallH;
            }
            if (!pixels || width <= 0 || height <= 0)
                return;
            brls::sync(
                [this, token, pixels, width, height]
                {
                    if (!*token || !captureView || captureTexture)
                        return;
                    captureTexture = nvgCreateImageRGBA(brls::Application::getNVGContext(), width, height, 0, pixels.get());
                    if (captureTexture)
                        captureView->show(captureTexture);
                });
        });
}

brls::View* LockActivity::createContentView()
{
    if (!info.avatar.empty())
        avatarTexture = nvgCreateImageMem(brls::Application::getNVGContext(), 0, info.avatar.data(), (int)info.avatar.size());

    pinMode = pin::isSet();

    auto* root = new brls::Box(brls::Axis::COLUMN);
    root->setDimensions(1280, 720);
    root->setBackgroundColor(CREAM);
    // Com PIN o foco fica nas teclas do teclado; sem PIN a tela toda recebe o A.
    root->setFocusable(!pinMode);
    root->setHideHighlight(true);
    // O A e tratado pela tela toda: sem isso o borealis pisca o "click pulse"
    // azul sobre os 1280x720 a cada toque.
    root->setHideClickAnimation(true);

    // Ultima captura atras de tudo (carregada em segundo plano; aparece com fade).
    if (config::getBool("lock_capture", true))
    {
        captureView = new LockCapture(pinMode ? 76 : 122);
        root->addView(captureView);
        loadCapture();
    }

    // Topo: marca e status.
    auto* top = new brls::Box(brls::Axis::ROW);
    top->setHeight(92);
    top->setPadding(0, 64, 0, 64);
    top->setAlignItems(brls::AlignItems::CENTER);
    top->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    top->addView(makeLabel("S W I T C H   H O M E", DISPLAY_BOLD, 22, INK));
    status = makeLabel("", TEXT_BOLD, 18, INK);
    status->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    top->addView(status);
    root->addView(top);

    // Meio: relogio/usuario a esquerda, software em pausa a direita.
    auto* middle = new brls::Box(brls::Axis::ROW);
    middle->setGrow(1);
    middle->setPadding(pinMode ? 20 : 36, 64, 0, 64);
    middle->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);

    auto* left = new brls::Box(brls::Axis::COLUMN);
    clock      = makeLabel("--:--", DISPLAY, 200, INK);
    clock->setMarginTop(-10);
    left->addView(clock);
    date = makeLabel("", TEXT_BOLD, 20, INK);
    date->setMarginTop(4);
    left->addView(date);

    auto* user = new brls::Box(brls::Axis::ROW);
    user->setMarginTop(54);
    user->setAlignItems(brls::AlignItems::CENTER);
    user->addView(new AvatarView(avatarTexture, info.userName));
    auto* name = makeLabel(info.userName.empty() ? std::string(tr("Usuario")) : info.userName, TEXT_BOLD, 22, INK);
    name->setMarginLeft(16);
    user->addView(name);
    left->addView(user);
    middle->addView(left);

    if (pinMode)
    {
        pinPad = new pin::PinPad(pin::PinPad::Mode::Check,
            info.userName.empty() ? std::string(tr("Tela bloqueada")) : i18n::format(tr("Perfil %s"), info.userName.c_str()));
        // Tela preta (indo dormir ou ainda aparecendo): teclas nao digitam as cegas.
        pinPad->canType = [this] { return black.getValue() <= 0.0f; };
        pinPad->onDone = [this](const std::string&)
        {
            sysapp::log("bloqueio: PIN certo");
            pinPassed = true;
            if (!unlockNow())
                pinPassed = false; // outra tela por cima: o HOME nao abre depois sem PIN
        };
        middle->addView(pinPad);
    }
    else if (!info.pausedTitle.empty())
    {
        // Cartao translucido: o titulo do jogo segue legivel sobre a captura.
        auto* right = new brls::Box(brls::Axis::COLUMN);
        right->setWidth(204 + 32);
        right->setPadding(16, 16, 16, 16);
        right->setMarginTop(-16);
        right->setMarginRight(-16);
        right->setAlignSelf(brls::AlignSelf::FLEX_START);
        right->setCornerRadius(16);
        right->setBackgroundColor(nvgRGBAf(CREAM.r, CREAM.g, CREAM.b, 0.82f));
        right->addView(makeLabel(tr("E M   P A U S A"), TEXT_BOLD, 13, INK));

        auto* cover = new brls::Box(brls::Axis::COLUMN);
        cover->setDimensions(204, 204);
        cover->setMarginTop(12);
        cover->setCornerRadius(10);
        cover->setBackgroundColor(info.pausedColor);
        cover->setAlignItems(brls::AlignItems::CENTER);
        cover->setJustifyContent(brls::JustifyContent::CENTER);
        if (info.pausedTexture)
        {
            auto* art = new TextureView(info.pausedTexture, 10);
            art->setDimensions(204, 204);
            cover->addView(art);
        }
        else
        {
            auto* mono = makeLabel(info.pausedMonogram, DISPLAY, 110, nvgRGBA(255, 255, 255, 230));
            mono->setHorizontalAlign(brls::HorizontalAlign::CENTER);
            cover->addView(mono);
        }
        right->addView(cover);

        auto* title = makeLabel(upper(info.pausedTitle), DISPLAY_BOLD, 30, INK);
        title->setMarginTop(14);
        title->setSingleLine(false);
        right->addView(title);
        auto* sub = makeLabel(tr("A volta direto para ele"), TEXT, 16, MUTED);
        sub->setMarginTop(6);
        right->addView(sub);
        middle->addView(right);
    }
    root->addView(middle);

    // Faixa inferior.
    auto* band = new brls::Box(brls::Axis::ROW);
    if (pinMode)
    {
        // Sem "Toque para entrar": so o PIN abre. Dicas como no preview aprovado.
        band->setHeight(76);
        band->setPadding(0, 64, 0, 64);
        band->setBackgroundColor(BAND);
        band->setAlignItems(brls::AlignItems::CENTER);
        auto* typeHint = touchHint("A", makeLabel(tr("Digitar"), TEXT_BOLD, 18, INK), 8);
        band->addView(typeHint);
        auto* eraseHint = touchHint("B", makeLabel(tr("Apagar"), TEXT_BOLD, 18, INK), 8);
        eraseHint->setMarginLeft(30);
        band->addView(eraseHint);
        auto* spacer = new brls::Box();
        spacer->setGrow(1);
        band->addView(spacer);
        band->addView(makeLabel(tr("Toque tambem funciona"), TEXT_BOLD, 18, MUTED));
        root->addView(band);
        root->addView(new BlackCover(&black));
        root->addView(new RawInputProbe(&shownAt));
        root->registerAction(tr("Apagar"), brls::BUTTON_B,
            [this](brls::View*)
            {
                if (pinPad && black.getValue() <= 0.0f)
                    pinPad->erase();
                return true;
            },
            true);
        if (black.getValue() <= 0.0f)
            shownAt = armGetSystemTick();
        tick();
        timer.setCallback([this] { tick(); });
        timer.start(1000);
        return root;
    }
    band->setHeight(122);
    band->setPadding(0, 64, 0, 64);
    band->setBackgroundColor(BAND);
    band->setAlignItems(brls::AlignItems::CENTER);
    band->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    auto* hint = new brls::Box(brls::Axis::ROW);
    hint->setAlignItems(brls::AlignItems::CENTER);
    hint->addView(makeLabel(tr("Aperte"), TEXT_BOLD, 22, INK));
    auto* key = new ButtonIcon("A");
    key->setMarginLeft(12);
    key->setMarginRight(12);
    hint->addView(key);
    hint->addView(makeLabel(tr("tres vezes"), TEXT_BOLD, 22, INK));
    dots = new LockDots();
    dots->setMarginLeft(24);
    hint->addView(dots);
    band->addView(hint);

    // Botao de toque a direita: um toque desbloqueia direto. Nao e focavel (o A
    // continua na tela toda); o toque chega nele pelo hitTest da Box.
    auto* touchButton = new brls::Box(brls::Axis::ROW);
    touchButton->setHeight(68);
    touchButton->setPadding(0, 30, 0, 22);
    touchButton->setCornerRadius(34);
    touchButton->setBackgroundColor(INK);
    touchButton->setAlignItems(brls::AlignItems::CENTER);
    auto* unlockIcon = new UnlockIcon();
    unlockIcon->setMarginRight(14);
    touchButton->addView(unlockIcon);
    touchButton->addView(makeLabel(tr("Toque para entrar"), TEXT_BOLD, 22, CREAM));
    touchButton->addGestureRecognizer(new brls::TapGestureRecognizer(
        [this](brls::TapGestureStatus status, brls::Sound*)
        {
            // Ignora enquanto a tela esta preta (indo dormir ou ainda aparecendo).
            if (status.state == brls::GestureState::END && black.getValue() <= 0.0f)
            {
                sysapp::log("bloqueio: desbloqueio pelo toque");
                unlockNow();
            }
        }));
    band->addView(touchButton);
    root->addView(band);
    root->addView(new BlackCover(&black));
    root->addView(new RawInputProbe(&shownAt));

    root->registerAction(tr("Entrar"), brls::BUTTON_A,
        [this](brls::View*)
        {
            press();
            return true;
        },
        true);
    // B nao sai do bloqueio; o botao HOME sai direto (tratado pelo HOME via unlockNow).
    root->registerAction("", brls::BUTTON_B, [](brls::View*) { return true; }, true);
    // Toque fora do botao nao faz nada: a tela nao abre sem querer (bolso, mochila).

    if (black.getValue() <= 0.0f)
        shownAt = armGetSystemTick(); // sem preto: ja aparece agora (boot)
    tick();
    timer.setCallback([this] { tick(); });
    timer.start(1000);
    return root;
}

void LockActivity::tick()
{
    // Diagnostico do atraso no A: o timer e de 1 s; um intervalo bem maior quer
    // dizer que a thread da interface ficou presa (e os toques esperaram).
    uint64_t nowTick = armGetSystemTick();
    if (lastTick)
    {
        uint64_t gapMs = armTicksToNs(nowTick - lastTick) / 1000000ULL;
        if (gapMs > 1500)
            sysapp::log("bloqueio: interface parada %llu ms", (unsigned long long)gapMs);
    }
    lastTick = nowTick;

    std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_r(&now, &local);
    char text[16];
    std::strftime(text, sizeof text, "%H:%M", &local);
    if (clock)
        clock->setText(text);

    static const char* weekdays[] = { "DOMINGO", "SEGUNDA", "TERCA", "QUARTA", "QUINTA", "SEXTA", "SABADO" };
    static const char* months[]   = { "JANEIRO", "FEVEREIRO", "MARCO", "ABRIL", "MAIO", "JUNHO", "JULHO", "AGOSTO",
          "SETEMBRO", "OUTUBRO", "NOVEMBRO", "DEZEMBRO" };
    static const char* weekdaysEn[] = { "SUNDAY", "MONDAY", "TUESDAY", "WEDNESDAY", "THURSDAY", "FRIDAY", "SATURDAY" };
    static const char* monthsEn[]   = { "JANUARY", "FEBRUARY", "MARCH", "APRIL", "MAY", "JUNE", "JULY", "AUGUST",
          "SEPTEMBER", "OCTOBER", "NOVEMBER", "DECEMBER" };
    char dateText[64];
    if (i18n::english())
        std::snprintf(dateText, sizeof dateText, "%s, %s %d", weekdaysEn[local.tm_wday], monthsEn[local.tm_mon], local.tm_mday);
    else
        std::snprintf(dateText, sizeof dateText, "%s, %d DE %s", weekdays[local.tm_wday], local.tm_mday, months[local.tm_mon]);
    if (date)
        date->setText(dateText);

    if (status && info.status)
        status->setText(info.status());

    // Toques soltos expiram depois de 2 s sem continuar.
    if (presses > 0 && armGetSystemTick() - lastPress > armGetSystemTickFreq() * 2)
    {
        presses = 0;
        if (dots)
            dots->setCount(0);
    }
}

void LockActivity::press()
{
    if (unlocked)
        return;
    presses++;
    lastPress = armGetSystemTick();
    if (shownAt)
        sysapp::log("bloqueio: A %d apos %llu ms", presses,
            (unsigned long long)(armTicksToNs(lastPress - shownAt) / 1000000ULL));
    if (dots)
        dots->setCount(presses);
    if (presses < 3)
        return;
    unlockNow();
}

bool LockActivity::unlockNow()
{
    if (unlocked)
        return true;
    // Com PIN, o botao HOME nao abre: engole e continua pedindo o PIN.
    if (pinMode && !pinPassed)
    {
        sysapp::log("bloqueio: HOME ignorado (falta o PIN)");
        return true;
    }
    // popActivity tira a tela do topo: se outra (ex.: menu de energia) esta por cima,
    // fecharia a errada e o bloqueio ficaria preso na pilha.
    auto stack = brls::Application::getActivitiesStack();
    if (stack.empty() || stack.back() != this)
        return false;
    if (dots)
        dots->setCount(3);
    unlocked     = true;
    unlockedAt   = armGetSystemTick();
    auto handler = onUnlock;
    if (resumeAfter)
    {
        // Volta ao jogo: escurece ate o preto e so entao chama o dono, que retoma o
        // jogo e tira esta tela depois (o sistema segura o ultimo quadro do HOME ate
        // o jogo desenhar: ele precisa ser preto, nao a HOME).
        float from = black.getValue();
        black.reset(from);
        black.addStep(1.0f, 200, brls::EasingFunction::quadraticIn);
        // O fim tambem e chamado quando a animacao e interrompida: por setDark
        // (a tela ja fica preta, entrega igual) ou pelo destrutor (token falso).
        auto token = alive;
        black.setEndCallback(
            [this, token, handler](bool)
            {
                if (!*token)
                    return;
                brls::sync(
                    [this, token, handler]
                    {
                        if (!*token || handedOff)
                            return;
                        handedOff = true;
                        if (handler)
                            handler(this);
                    });
            });
        black.start();
        return true;
    }
    brls::Application::popActivity(brls::TransitionAnimation::FADE,
        [handler]
        {
            if (handler)
                handler(nullptr);
        });
    return true;
}

void LockActivity::setDark()
{
    black.reset(1.0f);
}

void LockActivity::reveal()
{
    if (unlocked || black.getValue() <= 0.0f)
        return;
    shownAt  = armGetSystemTick();
    lastTick = 0; // o tempo dormindo nao conta como interface parada
    sysapp::log("bloqueio: aparece");
    pinPassed = false; // acordou de novo: pede o PIN outra vez
    if (pinPad)
        pinPad->reset(); // digitos de antes de dormir nao ficam pela metade
    black.reset(black.getValue());
    black.addStep(0.0f, 250, brls::EasingFunction::quadraticOut);
    black.start();
}

bool LockActivity::stuckLeaving() const
{
    return unlocked && !resumeAfter && armGetSystemTick() - unlockedAt > armGetSystemTickFreq() * 2;
}

void LockActivity::onResume()
{
    if (handedOff && onBackOnTop)
        onBackOnTop(this);
}
