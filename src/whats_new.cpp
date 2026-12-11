#include "whats_new.hpp"

#include "config.hpp"
#include "i18n.hpp"
#include "system_applet.hpp"
#include "ui.hpp"
#include "updater.hpp"

#include <borealis.hpp>

#include <cstdio>
#include <memory>

using namespace ui;

namespace whats_new
{

// Ao publicar uma versao: acrescente a entrada no topo, com a data. Sem acentos, como o
// resto da interface.
const std::vector<Notes>& all()
{
    static const std::vector<Notes> notes = {
        {
            "0.7.0",
            "11/12/2026",
            {
                "Capa em foco com moldura dupla; so o jogo escolhido mostra o nome",
                "Barra de dicas mais limpa, com no maximo cinco atalhos",
                "Menu de energia redesenhado, com Desligar destacado em vermelho",
                "Pilulas de tema maiores, com o tema escolhido mais visivel",
                "Relogio menor e destaque sem o selo de captura",
                "Desempenho saiu do painel rapido (continua na aba Sistema)",
            },
            {},
        },
        {
            "0.6.0",
            "11/12/2026",
            {
                "Icones dos botoes iguais aos do sistema do Switch",
                "Tema claro, escuro ou automatico direto no painel rapido",
                "Ultima captura na tela de bloqueio, com degrade (Configuracoes > Captura na tela de bloqueio)",
            },
            {
                "Lista de Configuracoes anda um item por toque, sem pular dois",
            },
        },
        {
            "0.5.0",
            "10/12/2026",
            {
                "Tema automatico: claro de dia e escuro a noite, com horarios ajustaveis",
                "Nome e foto proprios no perfil do Switch Home, sem mudar a conta do console",
                "Item Celular na aba Sistema: QR code abre a pagina de ajustes no celular",
                "Trocar foto, nome e tema pelo celular",
            },
            {},
        },
        {
            "0.4.0",
            "10/12/2026",
            {
                "Loja de homebrews na aba Homebrews, com o catalogo da Homebrew App Store",
                "Busca, categorias e ordem por downloads, data ou nome",
                "Instalar, atualizar e remover apps sem sair da HOME",
                "Aviso antes de instalar app que grava fora de /switch ou que ja esta no cartao",
                "Selo ATUALIZAR nos homebrews com versao nova na loja",
            },
            {},
        },
        {
            "0.3.3",
            "10/12/2026",
            {
                "Modo de seguranca: volta ao HOME original se o Switch Home falhar varias vezes no boot",
                "Abrir jogo mesmo sem a atualizacao obrigatoria",
                "Filtros na fileira (X): busca, A-Z, recentes, favoritos e mais jogados",
                "Papel de parede e pacotes de tema",
                "Atalhos para sites e homebrew com argumentos",
                "Ordem dos jogos separada para emuMMC e sysMMC",
                "PIN na tela de bloqueio",
                "Switch Home em ingles: Ajustes > Idioma",
                "Estatisticas: ultimos 14 dias, dias da semana e horarios",
                "Capturas do jogo no destaque",
                "Energia junta descansar, reiniciar e desligar",
                "Aviso de novidades: aparece uma vez depois de cada atualizacao",
                "Configuracoes > Novidades mostra estas notas de novo",
                "Lista de fuso horario em ordem alfabetica, abrindo no fuso atual",
            },
            {
                "Abrir a lista de fuso horario nao derruba mais o console",
                "Wi-Fi, Bluetooth e NFC mostram o estado real e nao alternam se a leitura falhar",
                "Ajustes salvos com seguranca: desligar no meio da gravacao nao apaga mais nada",
                "Ordem de jogos com muitos titulos nao e mais cortada ao salvar",
                "Atualizacao ja baixada nao e oferecida de novo; o aviso de reiniciar espera o desbloqueio",
                "Usuario sem foto nao mostra mais a foto do usuario anterior",
                "Tela no PC volta depois de tirar e recolocar o cabo USB",
                "Musica de fundo volta a tocar depois de um erro de leitura do cartao",
                "Fileira de jogos mais leve ao trocar de jogo",
            },
        },
        {
            "0.3.2",
            "09/12/2026",
            {
                "Tocar numa dica da barra de baixo faz o mesmo que apertar o botao",
                "Vale na HOME, Modulos, Desempenho, Ajustes e painel rapido",
            },
            {},
        },
        {
            "0.3.1",
            "09/12/2026",
            {
                "Tela de bloqueio com o botao \"Toque para entrar\"",
                "Novas telas: Ajustes, Desempenho, painel rapido, Tema, Musica e USB",
            },
            {
                "Tela de bloqueio le todos os controles e nao pisca mais em azul no A",
                "Sistema > Modulos: a lista nao cobre mais a barra e anda um item por toque",
            },
        },
        {
            "0.3.0",
            "09/12/2026",
            {
                "Painel Opcoes do jogo: informacoes, verificar, arquivar e apagar",
                "Sistema > Atualizar: baixa a versao nova direto do GitHub",
            },
            {
                "Setas andam um jogo por toque, inclusive perto da borda da tela",
            },
        },
    };
    return notes;
}

namespace
{

// Coluna das notas sem alvo de toque: o ScrollingFrame procura o "item focavel do topo"
// com hitTest, e um Box comum (nao focavel) viraria o foco, com realce e som. Sem alvo, o
// foco fica no proprio frame e o toque cai nele (o arrastar continua rolando).
class NotesColumn : public brls::Box
{
  public:
    NotesColumn() : brls::Box(brls::Axis::COLUMN) {}
    brls::View* hitTest(brls::Point) override { return nullptr; }
};

const char* SEEN_KEY  = "notes_seen";
const float BODY_MAX  = 330;
const float PANEL_WIDTH = 720;
const float PANEL_SIDE  = 34; // padding lateral do painel
const float TEXT_WIDTH = 590;

brls::Box* makeChip(const std::string& text, NVGcolor bg, NVGcolor fg)
{
    auto* chip = new brls::Box(brls::Axis::ROW);
    chip->setPadding(5, 11, 5, 11);
    chip->setCornerRadius(12);
    chip->setBackgroundColor(bg);
    chip->addView(makeLabel(text, TEXT_BOLD, 13, fg));
    auto* row = new brls::Box(brls::Axis::ROW); // o chip nao estica na largura toda
    row->setMarginTop(14);
    row->setMarginBottom(6);
    row->addView(chip);
    return row;
}

brls::Box* makeBullet(const std::string& text, NVGcolor dot)
{
    auto* row = new brls::Box(brls::Axis::ROW);
    row->setAlignItems(brls::AlignItems::FLEX_START);
    row->setPadding(6, 0, 6, 0);
    auto* mark = new brls::Box();
    mark->setSize(brls::Size(7, 7));
    mark->setCornerRadius(3.5f);
    mark->setBackgroundColor(dot);
    mark->setMargins(11, 15, 0, 4);
    row->addView(mark);
    auto* label = makeLabel(text, TEXT, 19, INK);
    label->setSingleLine(false);
    // Largura fixa sem encolher: o yoga usa o padrao web (shrink 1) e, no primeiro calculo,
    // a coluna ainda tem largura 0; o texto encolhia, quebrava palavra a palavra e a altura
    // enorme ficava no cache (linhas muito separadas).
    label->setWidth(TEXT_WIDTH);
    label->setShrink(0);
    row->addView(label);
    return row;
}

void addVersion(brls::Box* content, const Notes& notes, bool heading)
{
    if (heading)
    {
        auto* head = new brls::Box(brls::Axis::ROW);
        head->setAlignItems(brls::AlignItems::FLEX_END);
        head->setMarginTop(content->getChildren().empty() ? 0 : 22);
        head->addView(makeLabel(notes.version, DISPLAY_BOLD, 28, INK));
        if (!notes.date.empty())
        {
            auto* date = makeLabel(notes.date, TEXT_BOLD, 16, MUTED);
            date->setMarginLeft(12);
            date->setMarginBottom(3);
            head->addView(date);
        }
        content->addView(head);
    }
    if (!notes.added.empty())
    {
        content->addView(makeChip(tr("NOVO"), INK, CREAM));
        for (auto& line : notes.added)
            content->addView(makeBullet(tr(line), INK));
    }
    if (!notes.fixed.empty())
    {
        content->addView(makeChip(tr("CORRIGIDO"), BAND, INK));
        for (auto& line : notes.fixed)
            content->addView(makeBullet(tr(line), MUTED));
    }
}

void showDialog(const std::string& kicker, const std::string& title, const std::string& meta,
    const std::vector<const Notes*>& list)
{
    auto* backdrop = new brls::Box(brls::Axis::COLUMN);
    backdrop->setGrow(1);
    backdrop->setBackgroundColor(nvgRGBA(0, 0, 0, 170));
    backdrop->setAlignItems(brls::AlignItems::CENTER);
    backdrop->setJustifyContent(brls::JustifyContent::CENTER);

    auto* panel = new brls::Box(brls::Axis::COLUMN);
    panel->setWidth(PANEL_WIDTH);
    panel->setPadding(30, PANEL_SIDE, 26, PANEL_SIDE);
    panel->setCornerRadius(18);
    panel->setBackgroundColor(SURFACE);
    panel->addView(makeLabel(spaced(kicker), TEXT_BOLD, 16, MUTED));
    auto* titleLabel = makeLabel(title, DISPLAY_BOLD, 46, INK);
    titleLabel->setMarginTop(6);
    panel->addView(titleLabel);
    if (!meta.empty())
    {
        auto* metaLabel = makeLabel(meta, TEXT_BOLD, 17, MUTED);
        metaLabel->setMarginTop(8);
        panel->addView(metaLabel);
    }

    // Rola com o direcional (o proprio frame recebe o foco: nao ha itens focaveis) ou no toque.
    auto* scroll = new brls::ScrollingFrame();
    scroll->setMarginTop(18);
    scroll->setHeight(BODY_MAX);
    // Largura definida antes do setContentView, que copia a largura do frame para o conteudo
    // (sem isto o conteudo nasce com largura 0). Largura do painel menos o padding lateral.
    scroll->setWidth(PANEL_WIDTH - 2 * PANEL_SIDE);
    auto* content = new NotesColumn();
    for (const Notes* notes : list)
        addVersion(content, *notes, list.size() > 1);
    scroll->setContentView(content);
    panel->addView(scroll);

    auto* foot = new brls::Box(brls::Axis::ROW);
    foot->setAlignItems(brls::AlignItems::CENTER);
    foot->setMarginTop(20);
    auto* hint = makeLabel(tr("rolar com o direcional"), TEXT_BOLD, 16, MUTED);
    hint->setMarginRight(16);
    foot->addView(hint);
    auto* button = new brls::Box(brls::Axis::ROW);
    button->setGrow(1);
    button->setHeight(64);
    button->setCornerRadius(12);
    button->setBackgroundColor(INK);
    button->setAlignItems(brls::AlignItems::CENTER);
    button->setJustifyContent(brls::JustifyContent::CENTER);
    auto* key = makeLabel("A", TEXT_BOLD, 15, INK);
    key->setHorizontalAlign(brls::HorizontalAlign::CENTER);
    auto* keyDot = new brls::Box(brls::Axis::ROW);
    keyDot->setSize(brls::Size(26, 26));
    keyDot->setCornerRadius(13);
    keyDot->setBackgroundColor(CREAM);
    keyDot->setAlignItems(brls::AlignItems::CENTER);
    keyDot->setJustifyContent(brls::JustifyContent::CENTER);
    keyDot->setMarginRight(10);
    keyDot->addView(key);
    button->addView(keyDot);
    button->addView(makeLabel(tr("Entendi"), TEXT_BOLD, 22, CREAM));
    foot->addView(button);
    panel->addView(foot);
    backdrop->addView(panel);

    // Fecha uma vez so: o bloqueio de entrada da animacao nao vale para o toque, e um
    // segundo popActivity sobre a mesma tela a liberaria duas vezes.
    auto closing = std::make_shared<bool>(false);
    auto close   = [closing]
    {
        if (*closing)
            return;
        *closing = true;
        brls::Application::popActivity();
    };
    backdrop->setHideClickAnimation(true);
    backdrop->registerAction(tr("Entendi"), brls::BUTTON_A, [close](brls::View*) { close(); return true; });
    backdrop->registerAction(tr("Voltar"), brls::BUTTON_B, [close](brls::View*) { close(); return true; });
    button->addGestureRecognizer(new brls::TapGestureRecognizer(button, [close] { close(); }));

    brls::Application::pushActivity(new OverlayActivity(backdrop));
    // Notas curtas: o corpo encolhe para o texto (getHeight ja calcula o layout) e a dica
    // de rolar some.
    float height = content->getHeight();
    if (height > 0 && height <= BODY_MAX)
    {
        scroll->setHeight(height);
        hint->setVisibility(brls::Visibility::INVISIBLE);
    }
    brls::Application::giveFocus(scroll);

    // DIAG TEMPORARIO: medidas reais do layout (remover antes de publicar).
    brls::delay(800, [content, scroll]
        {
            FILE* f = std::fopen("sdmc:/switch/switch-home/notes_diag.log", "w");
            if (!f)
                return;
            std::fprintf(f, "scroll y=%.1f h=%.1f w=%.1f off=%.1f\n", scroll->getY(), scroll->getHeight(),
                scroll->getWidth(), scroll->getContentOffsetY());
            std::fprintf(f, "content y=%.1f h=%.1f w=%.1f\n", content->getY(), content->getHeight(), content->getWidth());
            int i = 0;
            for (brls::View* child : content->getChildren())
            {
                std::fprintf(f, "[%d] ly=%.1f h=%.1f w=%.1f\n", i++, child->getLocalY(), child->getHeight(), child->getWidth());
                if (auto* box = dynamic_cast<brls::Box*>(child))
                    for (brls::View* sub : box->getChildren())
                        std::fprintf(f, "    sub lx=%.1f ly=%.1f h=%.1f w=%.1f\n", sub->getLocalX(), sub->getLocalY(),
                            sub->getHeight(), sub->getWidth());
            }
            std::fclose(f);
        });
}

std::vector<const Notes*> pendingList(const std::string& seen, const std::string& current)
{
    std::vector<const Notes*> list;
    for (auto& notes : all())
    {
        if (updater::isNewer(notes.version, current))
            continue; // nota de versao futura (build de teste antiga)
        // Sem registro (instalou agora ou veio de antes do aviso): so a versao atual.
        if (seen.empty() ? notes.version != current : !updater::isNewer(notes.version, seen))
            continue;
        list.push_back(&notes);
    }
    return list;
}

} // namespace

bool hasPending()
{
    if (!sysapp::isHome())
        return false; // o .nro de teste divide o config.ini: nao gasta o aviso da HOME
    std::string current = updater::currentVersion();
    std::string seen    = config::get(SEEN_KEY);
    return seen != current && !pendingList(seen, current).empty();
}

void showAfterUpdate()
{
    if (!sysapp::isHome())
        return;
    std::string current = updater::currentVersion();
    std::string seen    = config::get(SEEN_KEY);
    if (seen == current)
        return;
    auto list = pendingList(seen, current);
    config::set(SEEN_KEY, current);
    if (list.empty())
        return;

    std::string meta;
    if (!seen.empty())
        meta = i18n::format(tr("antes: %s"), seen.c_str());
    if (list.size() == 1 && !list.front()->date.empty())
        meta += (meta.empty() ? "" : "  -  ") + i18n::format(tr("publicada em %s"), list.front()->date.c_str());
    sysapp::log("novidades: %s -> %s (%zu versoes)", seen.c_str(), current.c_str(), list.size());
    showDialog(tr("Switch Home atualizado"), i18n::format(tr("Novidades da %s"), current.c_str()), meta, list);
}

void showAll()
{
    std::vector<const Notes*> list;
    for (auto& notes : all())
        list.push_back(&notes);
    showDialog("Switch Home", tr("Notas das versoes"),
        i18n::format(tr("versao instalada: %s"), updater::currentVersion()), list);
}

} // namespace whats_new
