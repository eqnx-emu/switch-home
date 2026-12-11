#include "remote.hpp"

#include "config.hpp"
#include "i18n.hpp"
#include "profile.hpp"
#include "system_applet.hpp"
#include "theme.hpp"
#include "updater.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <borealis/extern/nlohmann/json.hpp>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <map>
#include <mutex>
#include <switch.h>
#include <vector>

namespace remote
{
namespace
{
// Tentativas com PIN errado antes de derrubar o servidor (4 digitos = 10 mil PINs).
constexpr int MAX_WRONG_PIN     = 10;
constexpr size_t MAX_HEADER     = 8 * 1024;
constexpr size_t MAX_BODY       = profile::AVATAR_MAX_BYTES + 1024;
constexpr int SOCKET_TIMEOUT_S  = 5;
constexpr u64 REQUEST_DEADLINE_NS = 15000000000ULL; // 15 s por pedido (foto de 512 KB com folga)

Thread g_thread;
bool g_open = false;             // thread criada (so a thread da interface mexe)
std::atomic<bool> g_quit {false};
std::atomic<bool> g_done {false};

std::mutex g_lock; // protege o que esta abaixo
std::string g_pin;
std::string g_user;
int g_wrong     = 0;
bool g_greeted  = false;
Events g_events;

struct Request
{
    std::string method, path;
    std::map<std::string, std::string> query;
    std::string body;
};

int hexValue(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

std::string urlDecode(const std::string& text)
{
    std::string out;
    for (size_t i = 0; i < text.size(); i++)
    {
        if (text[i] == '+')
            out += ' ';
        else if (text[i] == '%' && i + 2 < text.size() && hexValue(text[i + 1]) >= 0 && hexValue(text[i + 2]) >= 0)
        {
            out += (char)(hexValue(text[i + 1]) * 16 + hexValue(text[i + 2]));
            i += 2;
        }
        else
            out += text[i];
    }
    return out;
}

std::map<std::string, std::string> parseForm(const std::string& text)
{
    std::map<std::string, std::string> values;
    size_t start = 0;
    while (start <= text.size())
    {
        size_t end = text.find('&', start);
        if (end == std::string::npos)
            end = text.size();
        std::string pair = text.substr(start, end - start);
        size_t eq        = pair.find('=');
        if (!pair.empty())
            values[urlDecode(pair.substr(0, eq))] = eq == std::string::npos ? "" : urlDecode(pair.substr(eq + 1));
        start = end + 1;
    }
    return values;
}

bool sendAll(int sock, const char* data, size_t size)
{
    while (size > 0)
    {
        ssize_t sent = send(sock, data, size, 0);
        if (sent <= 0)
            return false;
        data += sent;
        size -= (size_t)sent;
    }
    return true;
}

void respond(int sock, int status, const char* type, const std::string& body, bool cache = false)
{
    const char* reason = status == 200 ? "OK"
        : status == 400                ? "Bad Request"
        : status == 403                ? "Forbidden"
        : status == 404                ? "Not Found"
        : status == 413                ? "Payload Too Large"
        : status == 431                ? "Request Header Fields Too Large"
                                       : "Internal Server Error";
    char header[256];
    int length = std::snprintf(header, sizeof header,
        "HTTP/1.1 %d %s\r\nContent-Type: %s\r\nContent-Length: %u\r\nConnection: close\r\nCache-Control: %s\r\n\r\n",
        status, reason, type, (unsigned)body.size(), cache ? "max-age=86400" : "no-store");
    if (sendAll(sock, header, (size_t)length))
        sendAll(sock, body.data(), body.size());
}

void respondJson(int sock, int status, const nlohmann::json& value)
{
    respond(sock, status, "application/json; charset=utf-8", value.dump());
}

void respondError(int sock, int status, const std::string& message)
{
    respondJson(sock, status, nlohmann::json { { "error", message } });
}

bool readFile(const std::string& path, std::string& out)
{
    FILE* file = std::fopen(path.c_str(), "rb");
    if (!file)
        return false;
    char buffer[4096];
    size_t read;
    while ((read = std::fread(buffer, 1, sizeof buffer, file)) > 0)
        out.append(buffer, read);
    std::fclose(file);
    return true;
}

// Le o pedido inteiro. false se a conexao caiu ou o pedido e invalido (ja respondido).
bool readRequest(int sock, Request& request)
{
    // Prazo do pedido inteiro: o SO_RCVTIMEO vale por recv, entao um cliente que manda
    // 1 byte a cada poucos segundos prenderia o servidor (e a trava de rede) sem fim.
    const u64 deadline = armGetSystemTick() + armNsToTicks(REQUEST_DEADLINE_NS);
    auto expired       = [deadline] { return g_quit || armGetSystemTick() > deadline; };
    std::string data;
    char buffer[2048];
    size_t headerEnd;
    while ((headerEnd = data.find("\r\n\r\n")) == std::string::npos)
    {
        if (data.size() > MAX_HEADER)
        {
            respondError(sock, 431, "header");
            return false;
        }
        if (expired())
            return false;
        ssize_t got = recv(sock, buffer, sizeof buffer, 0);
        if (got <= 0)
            return false;
        data.append(buffer, (size_t)got);
    }

    size_t lineEnd    = data.find("\r\n");
    std::string line  = data.substr(0, lineEnd);
    size_t space1     = line.find(' ');
    size_t space2     = line.find(' ', space1 + 1);
    if (space1 == std::string::npos || space2 == std::string::npos)
    {
        respondError(sock, 400, "request");
        return false;
    }
    request.method     = line.substr(0, space1);
    std::string target = line.substr(space1 + 1, space2 - space1 - 1);
    size_t question    = target.find('?');
    request.path       = target.substr(0, question);
    if (question != std::string::npos)
        request.query = parseForm(target.substr(question + 1));

    size_t contentLength = 0;
    size_t pos           = lineEnd + 2;
    while (pos < headerEnd)
    {
        size_t end        = data.find("\r\n", pos);
        std::string field = data.substr(pos, end - pos);
        pos               = end + 2;
        size_t colon      = field.find(':');
        if (colon == std::string::npos)
            continue;
        std::string name = field.substr(0, colon);
        std::transform(name.begin(), name.end(), name.begin(), [](unsigned char c) { return (char)std::tolower(c); });
        if (name == "content-length")
            contentLength = (size_t)std::strtoull(field.c_str() + colon + 1, nullptr, 10);
    }
    if (contentLength > MAX_BODY)
    {
        respondError(sock, 413, i18n::tr("Foto grande demais"));
        return false;
    }

    request.body = data.substr(headerEnd + 4);
    while (request.body.size() < contentLength)
    {
        if (expired())
            return false;
        ssize_t got = recv(sock, buffer, std::min(sizeof buffer, contentLength - request.body.size()), 0);
        if (got <= 0)
            return false;
        request.body.append(buffer, (size_t)got);
    }
    request.body.resize(contentLength);
    return true;
}

std::string themeModeName(theme::Mode mode)
{
    return mode == theme::Mode::Auto ? "auto" : mode == theme::Mode::Dark ? "dark" : "light";
}

nlohmann::json stateJson()
{
    nlohmann::json users = nlohmann::json::array();
    for (const auto& user : profile::listUsers())
        users.push_back({ { "id", user.id }, { "name", user.name }, { "account", user.accountName },
            { "customName", user.customName }, { "customPhoto", user.customPhoto } });

    std::time_t now = std::time(nullptr);
    std::tm local {};
    localtime_r(&now, &local);
    char clock[8];
    std::strftime(clock, sizeof clock, "%H:%M", &local);

    std::string current;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        current = g_user;
    }
    return {
        { "users", users },
        { "current", current },
        { "maxName", profile::NAME_MAX_CHARS },
        { "lang", i18n::english() ? "en" : "pt" },
        { "time", clock },
        { "version", updater::currentVersion() },
        { "theme",
            { { "mode", themeModeName(theme::mode()) }, { "light", theme::lightHour() }, { "dark", theme::darkHour() },
                { "darkNow", theme::wantDark() }, { "next", theme::nextChange() }, { "pack", !theme::active().empty() } } },
    };
}

// O id precisa ser de um usuario do console (nada de caminho montado pelo cliente).
bool knownUser(const std::string& id, AccountUid& uid)
{
    if (!profile::parseId(id, uid))
        return false;
    for (const auto& user : profile::listUsers())
        if (user.id == id)
            return true;
    return false;
}

void handleApi(int sock, const Request& request, const Events& events)
{
    const std::string& path = request.path;
    if (path == "/api/state" && request.method == "GET")
    {
        respondJson(sock, 200, stateJson());
        return;
    }

    if (path == "/api/theme" && request.method == "POST")
    {
        auto form        = parseForm(request.body);
        std::string mode = form["mode"];
        if (mode != "light" && mode != "dark" && mode != "auto")
        {
            respondError(sock, 400, "mode");
            return;
        }
        if (form.count("light") && form.count("dark"))
        {
            int light = std::atoi(form["light"].c_str());
            int dark  = std::atoi(form["dark"].c_str());
            if (light < 0 || light > 23 || dark < 0 || dark > 23)
            {
                respondError(sock, 400, "hour");
                return;
            }
            theme::setHours(light, dark);
        }
        theme::setMode(mode == "auto" ? theme::Mode::Auto : mode == "dark" ? theme::Mode::Dark : theme::Mode::Light);
        sysapp::log("celular: tema %s %d-%d", mode.c_str(), theme::lightHour(), theme::darkHour());
        if (events.themeChanged)
            events.themeChanged();
        respondJson(sock, 200, stateJson());
        return;
    }

    if (path.rfind("/api/photo", 0) == 0 || path == "/api/name")
    {
        auto it        = request.query.find("id");
        std::string id = it == request.query.end() ? "" : it->second;
        AccountUid uid {};
        if (!knownUser(id, uid))
        {
            respondError(sock, 404, i18n::tr("Usuario nao encontrado"));
            return;
        }

        if (path == "/api/photo" && request.method == "GET")
        {
            auto photo = profile::loadPhoto(uid);
            if (photo.empty())
                respondError(sock, 404, "sem foto");
            else
                respond(sock, 200, "image/jpeg", std::string(photo.begin(), photo.end()));
            return;
        }
        if (path == "/api/photo" && request.method == "POST")
        {
            std::vector<unsigned char> jpeg(request.body.begin(), request.body.end());
            std::string error = profile::saveCustomPhoto(id, jpeg);
            sysapp::log("celular: foto %u bytes %s", (unsigned)jpeg.size(), error.empty() ? "ok" : error.c_str());
            if (!error.empty())
            {
                respondError(sock, 400, i18n::tr(error));
                return;
            }
            if (events.profileChanged)
                events.profileChanged(id, "photo");
            respondJson(sock, 200, stateJson());
            return;
        }
        if (path == "/api/photo/reset" && request.method == "POST")
        {
            profile::removeCustomPhoto(id);
            if (events.profileChanged)
                events.profileChanged(id, "reset");
            respondJson(sock, 200, stateJson());
            return;
        }
        if (path == "/api/name" && request.method == "POST")
        {
            profile::setCustomName(id, request.body);
            if (events.profileChanged)
                events.profileChanged(id, "name");
            respondJson(sock, 200, stateJson());
            return;
        }
    }
    respondError(sock, 404, "rota");
}

void handle(int sock, const Events& events)
{
    Request request;
    if (!readRequest(sock, request))
        return;

    if (request.method == "GET" && (request.path == "/" || request.path == "/index.html"))
    {
        std::string page;
        if (readFile("romfs:/web/index.html", page))
            respond(sock, 200, "text/html; charset=utf-8", page);
        else
            respondError(sock, 500, "pagina");
        return;
    }
    if (request.method == "GET" && request.path.rfind("/fonts/", 0) == 0)
    {
        static const char* const allowed[] = { "big_shoulders_900.ttf", "hanken_grotesk_600.ttf", "hanken_grotesk_700.ttf" };
        std::string name = request.path.substr(7);
        for (const char* file : allowed)
        {
            std::string font;
            if (name == file && readFile(std::string("romfs:/fonts/") + file, font))
            {
                respond(sock, 200, "font/ttf", font, true);
                return;
            }
        }
        respondError(sock, 404, "fonte");
        return;
    }
    if (request.path.rfind("/api/", 0) != 0)
    {
        respondError(sock, 404, "rota");
        return;
    }

    // Toda a API pede o PIN.
    auto pinIt        = request.query.find("pin");
    std::string given = pinIt == request.query.end() ? "" : pinIt->second;
    bool firstTime    = false;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        if (given.empty() || given != g_pin)
        {
            g_wrong++;
            bool tooMany = g_wrong >= MAX_WRONG_PIN;
            sysapp::log("celular: PIN errado (%d)", g_wrong);
            if (tooMany)
                g_quit = true;
            respondError(sock, 403, "PIN errado");
            if (tooMany && events.failed)
                events.failed("Muitas tentativas com PIN errado. Aperte X para um PIN novo.");
            return;
        }
        firstTime = !g_greeted;
        g_greeted = true;
    }
    if (firstTime && events.connected)
        events.connected();
    handleApi(sock, request, events);
}

void threadMain(void*)
{
    Events events;
    {
        std::lock_guard<std::mutex> guard(g_lock);
        events = g_events;
    }
    std::string error;
    {
        updater::NetSession net; // pedido ao nifm e sockets, como o OTA (mesma trava)
        if (!net.ok())
            error = "Sem conexao com a rede. Confira o Wi-Fi.";
        int server = -1;
        int port   = 0;
        if (error.empty() && !g_quit)
        {
            server = socket(AF_INET, SOCK_STREAM, 0);
            if (server < 0)
                error = "Nao foi possivel abrir a conexao.";
        }
        if (server >= 0)
        {
            int yes = 1;
            setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
            for (int candidate = PORT; candidate < PORT + 10 && !port; candidate++)
            {
                sockaddr_in addr {};
                addr.sin_family      = AF_INET;
                addr.sin_addr.s_addr = htonl(INADDR_ANY);
                addr.sin_port        = htons((uint16_t)candidate);
                if (bind(server, (sockaddr*)&addr, sizeof addr) == 0)
                    port = candidate;
            }
            if (!port || listen(server, 4) != 0)
                error = "Nao foi possivel abrir a conexao.";
        }
        uint32_t ip = (uint32_t)gethostid();
        if (error.empty() && !g_quit && (ip == 0 || ip == htonl(INADDR_LOOPBACK)))
            error = "Sem conexao com a rede. Confira o Wi-Fi.";

        if (error.empty() && !g_quit)
        {
            char address[32];
            std::snprintf(address, sizeof address, "%u.%u.%u.%u:%d", ip & 0xFF, (ip >> 8) & 0xFF, (ip >> 16) & 0xFF,
                (ip >> 24) & 0xFF, port);
            sysapp::log("celular: servidor em %s", address);
            if (events.ready)
                events.ready(address);

            while (!g_quit)
            {
                pollfd wait {};
                wait.fd     = server;
                wait.events = POLLIN;
                if (poll(&wait, 1, 250) <= 0)
                    continue;
                int client = accept(server, nullptr, nullptr);
                if (client < 0)
                    continue;
                timeval timeout {};
                timeout.tv_sec = SOCKET_TIMEOUT_S;
                setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
                setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
                try
                {
                    handle(client, events);
                }
                catch (const std::exception& e)
                {
                    sysapp::log("celular: erro no pedido: %s", e.what());
                }
                close(client);
            }
        }
        if (server >= 0)
            close(server);
    }
    if (!error.empty())
    {
        sysapp::log("celular: %s", error.c_str());
        if (!g_quit && events.failed)
            events.failed(error);
    }
    sysapp::log("celular: servidor fechado");
    g_done = true;
}
} // namespace

bool start(const std::string& pin, Events events)
{
    if (g_open)
    {
        if (!g_done)
            return !g_quit; // ja rodando: ok; fechando: tente de novo
        reap();
    }
    {
        std::lock_guard<std::mutex> guard(g_lock);
        g_pin     = pin;
        g_wrong   = 0;
        g_greeted = false;
        g_events  = std::move(events);
    }
    g_quit = false;
    g_done = false;
    // Thread do libnx (std::thread derrubou a HOME no boot como qlaunch; ver safe_mode).
    if (R_FAILED(threadCreate(&g_thread, threadMain, nullptr, nullptr, 0x10000, 0x2C, -2)))
        return false;
    if (R_FAILED(threadStart(&g_thread)))
    {
        threadClose(&g_thread);
        return false;
    }
    g_open = true;
    return true;
}

void stop()
{
    // A thread ainda pode avisar ate fechar: quem recebe confere se a tela continua aberta.
    g_quit = true;
}

void reap()
{
    if (!g_open || !g_done)
        return;
    threadWaitForExit(&g_thread); // ja terminou: volta na hora
    threadClose(&g_thread);
    g_open = false;
}

bool active()
{
    return g_open;
}

void setPin(const std::string& pin)
{
    std::lock_guard<std::mutex> guard(g_lock);
    g_pin     = pin;
    g_wrong   = 0;
}

void setCurrentUser(const std::string& id)
{
    std::lock_guard<std::mutex> guard(g_lock);
    g_user = id;
}

std::string makePin()
{
    u32 value = 0;
    randomGet(&value, sizeof value);
    char text[8];
    std::snprintf(text, sizeof text, "%04u", (unsigned)(value % 10000));
    return text;
}

} // namespace remote
