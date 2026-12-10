// Sistema > Estatisticas: totais de todo o historico (pdm:qry), ranking de horas,
// ultimos 14 dias e curiosidades (dia, horario e maior sequencia).

#include "stats_activity.hpp"
#include "i18n.hpp"
#include "ui.hpp"

#include <algorithm>
#include <cstdio>
#include <ctime>
#include <set>

using namespace ui;

namespace
{
// Dias desde 1970-01-01 (calendario civil), para contar dias seguidos sem fuso.
int64_t daysFromCivil(int64_t y, unsigned m, unsigned d)
{
    y -= m <= 2;
    const int64_t era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + (int64_t)doe - 719468;
}

int64_t dayOf(const std::tm& t) { return daysFromCivil(t.tm_year + 1900, (unsigned)t.tm_mon + 1, (unsigned)t.tm_mday); }

const char* DAY_NAMES[7]   = { "Domingo", "Segunda", "Terca", "Quarta", "Quinta", "Sexta", "Sabado" };
const char* MONTHS_PT[12]  = { "jan", "fev", "mar", "abr", "mai", "jun", "jul", "ago", "set", "out", "nov", "dez" };
const char* MONTHS_EN[12]  = { "Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec" };

std::string playtimeShort(uint64_t minutes)
{
    if (minutes < 60)
        return std::to_string(minutes) + " min";
    return stats::thousands(minutes / 60) + " h";
}

// Barra de participacao no ranking (fundo e parte do jogo).
class ShareBar : public brls::View
{
  public:
    explicit ShareBar(const float* value)
        : value(value)
    {
        setHeight(10);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, width, height, height / 2);
        NVGcolor track = INK;
        track.a        = 0.08f;
        nvgFillColor(vg, a(track));
        nvgFill(vg);
        float fill = std::clamp(*value, 0.0f, 1.0f) * width;
        if (fill < 2)
            return;
        nvgBeginPath(vg);
        nvgRoundedRect(vg, x, y, std::max(fill, height), height, height / 2);
        nvgFillColor(vg, a(INK));
        nvgFill(vg);
    }

  private:
    const float* value;
};

// Grafico dos ultimos 14 dias (minutos por dia; dia sem jogo vira um traco).
class DayChart : public brls::View
{
  public:
    explicit DayChart(const float* values)
        : values(values)
    {
        setHeight(92);
    }
    void draw(NVGcontext* vg, float x, float y, float width, float height, brls::Style style,
        brls::FrameContext* ctx) override
    {
        float top = 0;
        for (int i = 0; i < 14; i++)
            top = std::max(top, values[i]);
        const float gap = 6;
        float bar       = (width - gap * 13) / 14;
        for (int i = 0; i < 14; i++)
        {
            float bx = x + i * (bar + gap);
            nvgBeginPath(vg);
            if (values[i] <= 0 || top <= 0)
            {
                nvgRect(vg, bx, y + height - 4, bar, 4);
                NVGcolor zero = INK;
                zero.a        = 0.12f;
                nvgFillColor(vg, a(zero));
            }
            else
            {
                float h = std::max(6.0f, values[i] / top * height);
                nvgRoundedRectVarying(vg, bx, y + height - h, bar, h, 3, 3, 0, 0);
                NVGcolor ink = INK;
                ink.a        = 0.85f;
                nvgFillColor(vg, a(ink));
            }
            nvgFill(vg);
        }
    }

  private:
    const float* values;
};

brls::Box* makeBigBox(const std::string& key, brls::Label** value, brls::Label** unit)
{
    auto* box = new brls::Box(brls::Axis::COLUMN);
    box->setGrow(1);
    box->setWidth(1);
    box->setPadding(12, 18, 12, 18);
    box->setCornerRadius(14);
    box->setBackgroundColor(SURFACE);
    box->addView(makeLabel(spaced(key), TEXT_BOLD, 13, MUTED));
    auto* line = new brls::Box(brls::Axis::ROW);
    line->setAlignItems(brls::AlignItems::FLEX_END);
    line->setMarginTop(4);
    *value = makeLabel("-", DISPLAY_BOLD, 40, INK);
    line->addView(*value);
    *unit = makeLabel("", TEXT_BOLD, 18, MUTED);
    (*unit)->setMarginLeft(4);
    (*unit)->setMarginBottom(6);
    line->addView(*unit);
    box->addView(line);
    return box;
}
} // namespace

namespace stats
{
std::string thousands(uint64_t value)
{
    std::string digits = std::to_string(value);
    std::string out;
    const char sep = i18n::english() ? ',' : '.';
    for (size_t i = 0; i < digits.size(); i++)
    {
        if (i && (digits.size() - i) % 3 == 0)
            out += sep;
        out += digits[i];
    }
    return out;
}

Report collect(const std::vector<Game>& games, AccountUid uid)
{
    Report report;
    std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_r(&now, &local);
    report.today = dayOf(local);
    if (R_FAILED(pdmqryInitialize()))
        return report;

    // Totais e ranking: estatisticas por jogo (as mesmas do tempo de jogo da HOME).
    bool hasUid = accountUidIsValid(&uid);
    for (int s = 0; s < 2; s++)
    {
        if (s == 1 && !hasUid)
            continue;
        Totals& totals = report.scope[s];
        totals.ok      = true;
        for (size_t i = 0; i < games.size(); i++)
        {
            PdmPlayStatistics st {};
            Result rc = s == 0 ? pdmqryQueryPlayStatisticsByApplicationId(games[i].programId, false, &st)
                               : pdmqryQueryPlayStatisticsByApplicationIdAndUserAccountId(games[i].programId, uid, false, &st);
            if (R_FAILED(rc))
                continue;
            uint64_t minutes = st.playtime / 60000000000ULL;
            if (minutes || st.total_launches)
                totals.played++;
            totals.minutes += minutes;
            totals.sessions += st.total_launches;
            if (st.first_timestamp_user && (!totals.since || st.first_timestamp_user < totals.since))
                totals.since = st.first_timestamp_user;
            if (minutes)
                totals.top.emplace_back(i, minutes);
        }
        std::sort(totals.top.begin(), totals.top.end(),
            [](const auto& x, const auto& y) { return x.second > y.second; });
        if (totals.top.size() > 6)
            totals.top.resize(6);
    }

    // Ultimos 14 dias e curiosidades: registro de eventos do console (todos os perfis).
    // Um trecho de jogo vai do foco (abrir / voltar ao jogo) ate perder o foco, fechar
    // ou o console dormir. Cada trecho e dividido por hora local.
    s32 total = 0, start = 0, end = 0;
    if (R_SUCCEEDED(pdmqryGetAvailablePlayEventRange(&total, &start, &end)) && total > 0)
    {
        double daySec[14] = {}, weekSec[7] = {}, hourSec[24] = {};
        std::set<int64_t> playedDays;
        auto add = [&](uint64_t from, uint64_t to)
        {
            if (to <= from)
                return;
            to         = std::min<uint64_t>(to, from + 12 * 3600); // trecho sem fim registrado
            uint64_t t = from;
            while (t < to)
            {
                std::time_t when = (std::time_t)t;
                std::tm x {};
                localtime_r(&when, &x);
                uint64_t next = t + (3600 - (uint64_t)(x.tm_min * 60 + x.tm_sec));
                if (next > to || next <= t)
                    next = to;
                double sec = (double)(next - t);
                int64_t day = dayOf(x);
                weekSec[x.tm_wday] += sec;
                hourSec[x.tm_hour] += sec;
                playedDays.insert(day);
                int64_t back = report.today - day;
                if (back >= 0 && back < 14)
                    daySec[13 - back] += sec;
                t = next;
            }
        };
        uint64_t openId = 0, openTs = 0, resumeId = 0;
        auto close = [&](uint64_t ts)
        {
            if (openId)
                add(openTs, ts);
            openId = 0;
        };

        // So os jogos da lista: homebrew aberto como aplicativo (ids 05...) tambem gera
        // eventos e fazia os 14 dias somarem mais que o tempo total, que so conta jogos.
        std::set<uint64_t> known;
        for (const auto& g : games)
            known.insert(g.programId);

        std::vector<PdmPlayEvent> buffer(256);
        s32 index = start;
        for (int guard = 0; guard < 4096 && index <= end; guard++)
        {
            s32 out = 0;
            if (R_FAILED(pdmqryQueryPlayEvent(index, buffer.data(), (s32)buffer.size(), &out)) || out <= 0)
                break;
            for (s32 i = 0; i < out; i++)
            {
                const PdmPlayEvent& e = buffer[i];
                uint64_t ts           = e.timestamp_user;
                if (!ts)
                    continue;
                if (e.play_event_type == PdmPlayEventType_Applet)
                {
                    const auto& ap = e.event_data.applet;
                    if (ap.applet_id != AppletId_application || ap.log_policy != PdmPlayLogPolicy_All)
                        continue;
                    uint64_t id = ((uint64_t)ap.program_id[0] << 32) | ap.program_id[1];
                    if (!known.count(id))
                        continue;
                    switch (ap.event_type)
                    {
                    case PdmAppletEventType_Launch:
                    case PdmAppletEventType_InFocus:
                        close(ts);
                        openId = id;
                        openTs = ts;
                        break;
                    default: // perdeu o foco ou fechou
                        close(ts);
                        break;
                    }
                    resumeId = 0;
                }
                else if (e.play_event_type == PdmPlayEventType_PowerStateChange)
                {
                    // Valores vistos no registro do console: 0 ligou, 1 desligou/reiniciou,
                    // 2 entrou em descanso, 3 acordou. Descansando, o trecho fecha; ao
                    // acordar, o mesmo jogo volta a contar (ele so recebe foco de novo
                    // quando o usuario volta a ele).
                    uint8_t value = e.event_data.power_state_change.value;
                    if (value == 2)
                    {
                        if (openId)
                            resumeId = openId;
                        close(ts);
                    }
                    else if (value == 3)
                    {
                        if (resumeId && !openId)
                        {
                            openId = resumeId;
                            openTs = ts;
                        }
                    }
                    else if (value == 0)
                    {
                        // Ligou: se o desligamento anterior nao foi registrado (bateria,
                        // power segurado), o trecho aberto nao vale; descarta sem somar.
                        openId   = 0;
                        resumeId = 0;
                    }
                    else
                    {
                        close(ts);
                        resumeId = 0;
                    }
                }
                else if (e.play_event_type == PdmPlayEventType_Initialize)
                {
                    // Console ligou de novo: o fim do trecho anterior nao foi registrado.
                    openId   = 0;
                    resumeId = 0;
                }
            }
            index += out;
        }
        close((uint64_t)now);

        double any = 0;
        for (int i = 0; i < 7; i++)
            any += weekSec[i];
        if (any > 0)
        {
            report.eventsOk = true;
            for (int i = 0; i < 14; i++)
                report.dayMinutes[i] = (float)(daySec[i] / 60.0);
            report.favDay = (int)(std::max_element(weekSec, weekSec + 7) - weekSec);
            double best   = -1;
            for (int h = 0; h < 24; h++)
            {
                double sum = hourSec[h] + hourSec[(h + 1) % 24] + hourSec[(h + 2) % 24];
                if (sum > best)
                {
                    best            = sum;
                    report.bestHour = h;
                }
            }
            int run      = 0;
            int64_t prev = 0;
            for (int64_t day : playedDays)
            {
                run           = (run && day == prev + 1) ? run + 1 : 1;
                prev          = day;
                report.streak = std::max(report.streak, run);
            }
        }
    }
    pdmqryExit();
    return report;
}
} // namespace stats

StatsActivity::StatsActivity(std::vector<stats::Game> games, AccountUid uid, std::function<void(uint64_t)> onOpen)
    : games(std::move(games))
    , uid(uid)
    , onOpen(std::move(onOpen))
{
}

StatsActivity::~StatsActivity()
{
    *alive = false;
    brls::cancelDelay(toastDelay);
}

void StatsActivity::toast(const std::string& text)
{
    if (!toastBox)
        return;
    toastLabel->setText(text);
    toastBox->setVisibility(brls::Visibility::VISIBLE);
    brls::cancelDelay(toastDelay);
    auto* box  = toastBox;
    toastDelay = brls::delay(2600, [box] { box->setVisibility(brls::Visibility::GONE); });
}

void StatsActivity::setScope(int next)
{
    if (next == scope)
        return;
    if (next == 1 && loaded && !report.scope[1].ok)
    {
        toast(tr("Nenhum perfil selecionado"));
        return;
    }
    scope = next;
    fill();
}

void StatsActivity::openRow(int row)
{
    if (!loaded || row < 0 || row >= RANK_ROWS || !rankId[row])
        return;
    uint64_t id = rankId[row];
    auto open   = onOpen;
    brls::Application::popActivity(brls::TransitionAnimation::FADE,
        [open, id]
        {
            if (open)
                open(id);
        });
}

void StatsActivity::fill()
{
    for (int i = 0; i < 2; i++)
    {
        scopeChip[i]->setBackgroundColor(i == scope ? INK : SURFACE);
        scopeText[i]->setTextColor(i == scope ? CREAM : MUTED);
    }
    if (!loaded)
        return;

    const stats::Totals& t = report.scope[scope];
    if (t.minutes >= 60)
    {
        bigValue[0]->setText(stats::thousands(t.minutes / 60));
        bigUnit[0]->setText("h");
    }
    else
    {
        bigValue[0]->setText(std::to_string(t.minutes));
        bigUnit[0]->setText("min");
    }
    bigValue[1]->setText(stats::thousands(t.played));
    bigValue[2]->setText(stats::thousands(t.sessions));
    if (t.since)
    {
        std::time_t when = (std::time_t)t.since;
        std::tm x {};
        localtime_r(&when, &x);
        bigValue[3]->setText(upper(i18n::english() ? MONTHS_EN[x.tm_mon] : MONTHS_PT[x.tm_mon]) + " "
                             + std::to_string(x.tm_year + 1900));
    }
    else
        bigValue[3]->setText("-");

    // Ranking.
    uint64_t top = t.top.empty() ? 0 : t.top[0].second;
    for (int r = 0; r < RANK_ROWS; r++)
    {
        bool has = r < (int)t.top.size();
        rankId[r] = 0;
        if (!has)
        {
            rankRow[r]->setVisibility(r == 0 ? brls::Visibility::VISIBLE : brls::Visibility::GONE);
            if (r == 0)
            {
                rankPos[r]->setText("");
                rankSquare[r]->setVisibility(brls::Visibility::INVISIBLE);
                rankBar[r]->setVisibility(brls::Visibility::INVISIBLE);
                rankName[r]->setWidth(400);
                rankName[r]->setText(tr("Nenhum jogo com tempo registrado"));
                rankHours[r]->setText("");
                rankShare[r] = 0;
            }
            continue;
        }
        const stats::Game& game = games[t.top[r].first];
        rankRow[r]->setVisibility(brls::Visibility::VISIBLE);
        rankId[r] = game.programId;
        rankPos[r]->setText(std::to_string(r + 1));
        rankSquare[r]->setVisibility(brls::Visibility::VISIBLE);
        rankBar[r]->setVisibility(brls::Visibility::VISIBLE);
        rankName[r]->setWidth(210);
        rankSquare[r]->setBackgroundColor(game.color);
        rankMono[r]->setText(game.monogram);
        rankName[r]->setText(game.title);
        rankHours[r]->setText(playtimeShort(t.top[r].second));
        rankShare[r] = top ? (float)t.top[r].second / (float)top : 0;
    }
    // Foco num item que sumiu (o perfil tem menos jogos): volta para o primeiro.
    brls::View* focus = brls::Application::getCurrentFocus();
    for (int r = 1; r < RANK_ROWS; r++)
        if (focus == rankRow[r] && rankRow[r]->getVisibility() != brls::Visibility::VISIBLE)
            brls::Application::giveFocus(rankRow[0]);

    // Ultimos 14 dias e curiosidades (registro do console, todos os perfis).
    uint64_t chartMinutes = 0;
    for (int i = 0; i < 14; i++)
    {
        chartValues[i] = report.dayMinutes[i];
        chartMinutes += (uint64_t)report.dayMinutes[i];
    }
    std::string head = upper(tr("Ultimos 14 dias"));
    if (report.eventsOk)
        head += "  \xC2\xB7  " + playtimeShort(chartMinutes);
    if (scope == 1)
        head += "  \xC2\xB7  " + upper(tr("Console"));
    chartTitle->setText(head);
    std::time_t first = std::time(nullptr) - 13 * 86400;
    std::tm x {};
    localtime_r(&first, &x);
    char date[24];
    if (i18n::english())
        std::snprintf(date, sizeof date, "%s %d", MONTHS_EN[x.tm_mon], x.tm_mday);
    else
        std::snprintf(date, sizeof date, "%d %s", x.tm_mday, MONTHS_PT[x.tm_mon]);
    chartStart->setText(date);
    chartEnd->setText(tr("hoje"));

    if (!report.eventsOk)
    {
        for (auto* label : factValue)
            label->setText("-");
        return;
    }
    factValue[0]->setText(tr(DAY_NAMES[report.favDay]));
    char window[32];
    int endHour = (report.bestHour + 3) % 24;
    if (i18n::english())
        std::snprintf(window, sizeof window, "%02d:00 \xE2\x80\x93 %02d:00", report.bestHour, endHour);
    else
        std::snprintf(window, sizeof window, "%dh \xE2\x80\x93 %dh", report.bestHour, endHour);
    factValue[1]->setText(window);
    factValue[2]->setText(report.streak == 1 ? std::string(tr("1 dia"))
                                             : i18n::format(tr("%d dias"), report.streak));
}

brls::View* StatsActivity::createContentView()
{
    auto* root = new brls::Box(brls::Axis::COLUMN);
    root->setDimensions(1280, 720);
    root->setBackgroundColor(CREAM);

    // Cabecalho: titulo e escopo (L/R).
    auto* top = new brls::Box(brls::Axis::ROW);
    top->setHeight(124);
    top->setPadding(24, 64, 0, 64);
    top->setAlignItems(brls::AlignItems::FLEX_START);
    top->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    auto* heading = new brls::Box(brls::Axis::COLUMN);
    heading->addView(makeLabel(spaced(tr("Sistema")), TEXT_BOLD, 16, MUTED));
    auto* h2 = makeLabel(upper(tr("Estatisticas")), DISPLAY_BOLD, 58, INK);
    h2->setMarginTop(4);
    heading->addView(h2);
    top->addView(heading);

    auto* chipRow = new brls::Box(brls::Axis::ROW);
    chipRow->setMarginTop(42);
    chipRow->setAlignItems(brls::AlignItems::CENTER);
    chipRow->addView(new ButtonIcon("L"));
    const char* SCOPES[2] = { "Console", "Perfil atual" };
    for (int i = 0; i < 2; i++)
    {
        scopeChip[i] = new brls::Box(brls::Axis::ROW);
        scopeChip[i]->setMarginLeft(10);
        scopeChip[i]->setPadding(8, 16, 8, 16);
        scopeChip[i]->setCornerRadius(99);
        scopeText[i] = makeLabel(spaced(tr(SCOPES[i])), TEXT_BOLD, 14, MUTED);
        scopeChip[i]->addView(scopeText[i]);
        chipRow->addView(scopeChip[i]);
    }
    auto* rIcon = new ButtonIcon("R");
    rIcon->setMarginLeft(10);
    chipRow->addView(rIcon);
    top->addView(chipRow);
    root->addView(top);

    // Numeros grandes.
    auto* big = new brls::Box(brls::Axis::ROW);
    big->setPadding(0, 64, 0, 64);
    const char* BIG_NAMES[4] = { "Tempo total", "Jogos abertos", "Sessoes", "Registro desde" };
    for (int i = 0; i < 4; i++)
    {
        auto* box = makeBigBox(tr(BIG_NAMES[i]), &bigValue[i], &bigUnit[i]);
        if (i)
            box->setMarginLeft(14);
        big->addView(box);
    }
    root->addView(big);

    // Ranking a esquerda; 14 dias e curiosidades a direita.
    auto* cols = new brls::Box(brls::Axis::ROW);
    cols->setGrow(1);
    cols->setPadding(14, 64, 16, 64);

    auto* rank = new brls::Box(brls::Axis::COLUMN);
    rank->setGrow(1.15f);
    rank->setWidth(1);
    rank->setPadding(16, 20, 16, 20);
    rank->setCornerRadius(16);
    rank->setBackgroundColor(SURFACE);
    auto* rankHead = makeLabel(spaced(tr("Mais jogados")), TEXT_BOLD, 14, MUTED);
    rankHead->setMarginBottom(8);
    rank->addView(rankHead);
    for (int r = 0; r < RANK_ROWS; r++)
    {
        auto* row = new brls::Box(brls::Axis::ROW);
        row->setHeight(40);
        row->setMarginTop(r ? 3 : 0);
        row->setPadding(0, 10, 0, 6);
        row->setCornerRadius(10);
        row->setAlignItems(brls::AlignItems::CENTER);
        row->setFocusable(true);
        row->setHighlightCornerRadius(10);
        row->setHideHighlightBackground(true);

        rankPos[r] = makeLabel("", DISPLAY_BOLD, 20, MUTED);
        rankPos[r]->setWidth(26);
        row->addView(rankPos[r]);
        rankSquare[r] = new brls::Box(brls::Axis::ROW);
        rankSquare[r]->setDimensions(30, 30);
        rankSquare[r]->setCornerRadius(6);
        rankSquare[r]->setMarginRight(12);
        rankSquare[r]->setAlignItems(brls::AlignItems::CENTER);
        rankSquare[r]->setJustifyContent(brls::JustifyContent::CENTER);
        rankMono[r] = makeLabel("", TEXT_BOLD, 12, nvgRGB(0xff, 0xff, 0xff));
        rankSquare[r]->addView(rankMono[r]);
        row->addView(rankSquare[r]);
        rankName[r] = makeLabel("", TEXT_BOLD, 17, INK);
        rankName[r]->setWidth(210);
        row->addView(rankName[r]);
        auto* bar = new ShareBar(&rankShare[r]);
        bar->setGrow(1);
        bar->setMarginLeft(14);
        bar->setMarginRight(14);
        rankBar[r] = bar;
        row->addView(bar);
        rankHours[r] = makeLabel("", TEXT_BOLD, 17, INK);
        rankHours[r]->setWidth(76);
        rankHours[r]->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
        row->addView(rankHours[r]);

        row->registerClickAction(
            [this, r](brls::View*)
            {
                openRow(r);
                return true;
            });
        row->addGestureRecognizer(new brls::TapGestureRecognizer(row));
        rankRow[r] = row;
        rank->addView(row);
        if (r)
            row->setVisibility(brls::Visibility::GONE);
    }
    // Enquanto le o historico, a primeira linha avisa (e segura o foco).
    rankSquare[0]->setVisibility(brls::Visibility::INVISIBLE);
    rankBar[0]->setVisibility(brls::Visibility::INVISIBLE);
    rankName[0]->setText(tr("Lendo o historico..."));
    rankName[0]->setWidth(400);
    cols->addView(rank);

    auto* side = new brls::Box(brls::Axis::COLUMN);
    side->setGrow(1);
    side->setWidth(1);
    side->setMarginLeft(20);

    auto* chartBox = new brls::Box(brls::Axis::COLUMN);
    chartBox->setPadding(16, 20, 14, 20);
    chartBox->setCornerRadius(16);
    chartBox->setBackgroundColor(SURFACE);
    chartTitle = makeLabel(upper(tr("Ultimos 14 dias")), TEXT_BOLD, 14, MUTED);
    chartBox->addView(chartTitle);
    auto* chart = new DayChart(chartValues);
    chart->setMarginTop(12);
    chartBox->addView(chart);
    auto* dates = new brls::Box(brls::Axis::ROW);
    dates->setMarginTop(6);
    dates->setJustifyContent(brls::JustifyContent::SPACE_BETWEEN);
    chartStart = makeLabel("", TEXT_BOLD, 13, MUTED);
    chartEnd   = makeLabel("", TEXT_BOLD, 13, MUTED);
    chartEnd->setHorizontalAlign(brls::HorizontalAlign::RIGHT);
    dates->addView(chartStart);
    dates->addView(chartEnd);
    chartBox->addView(dates);
    side->addView(chartBox);

    auto* facts = new brls::Box(brls::Axis::ROW);
    facts->setMarginTop(14);
    facts->setPadding(16, 20, 16, 20);
    facts->setCornerRadius(16);
    facts->setBackgroundColor(SURFACE);
    const char* FACT_NAMES[3] = { "Dia favorito", "Horario", "Sequencia" };
    for (int i = 0; i < 3; i++)
    {
        auto* fact = new brls::Box(brls::Axis::COLUMN);
        fact->setGrow(1);
        fact->setWidth(1);
        if (i)
            fact->setMarginLeft(10);
        fact->addView(makeLabel(spaced(tr(FACT_NAMES[i])), TEXT_BOLD, 12, MUTED));
        factValue[i] = makeLabel("-", TEXT_BOLD, 19, INK);
        factValue[i]->setMarginTop(3);
        fact->addView(factValue[i]);
        facts->addView(fact);
    }
    side->addView(facts);
    cols->addView(side);
    root->addView(cols);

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
    };
    hint("A", tr("Abrir jogo"), true);
    hint("L", tr("Console / Perfil"), false);
    hint("B", tr("Voltar"), false);
    auto* spacer = new brls::Box();
    spacer->setGrow(1);
    band->addView(spacer);
    band->addView(makeLabel(tr("Dados do registro de uso do console"), TEXT, 16, MUTED));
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

    root->registerAction(tr("Console"), brls::BUTTON_LB,
        [this](brls::View*)
        {
            setScope(0);
            return true;
        });
    root->registerAction(tr("Perfil atual"), brls::BUTTON_RB,
        [this](brls::View*)
        {
            setScope(1);
            return true;
        });
    root->registerAction(tr("Voltar"), brls::BUTTON_B,
        [](brls::View*)
        {
            brls::Application::popActivity();
            return true;
        });

    fill();

    // Le o historico fora da thread da tela.
    auto token = alive;
    auto list  = games;
    auto user  = uid;
    brls::async(
        [this, token, list, user]
        {
            stats::Report result = stats::collect(list, user);
            brls::sync(
                [this, token, result]
                {
                    if (!*token)
                        return;
                    report = result;
                    loaded = true;
                    if (scope == 1 && !report.scope[1].ok)
                        scope = 0;
                    fill();
                });
        });
    return root;
}
