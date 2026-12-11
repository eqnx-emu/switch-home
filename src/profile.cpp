#include "profile.hpp"

#include "config.hpp"
#include "updater.hpp"

#include <cstdio>
#include <cstring>
#include <sys/stat.h>

namespace profile
{
namespace
{
const char* AVATARS_DIR = "sdmc:/switch/switch-home/avatars/";

bool openAccounts()
{
    return R_SUCCEEDED(accountInitialize(AccountServiceType_System))
        || R_SUCCEEDED(accountInitialize(AccountServiceType_Application));
}

// Tamanho da imagem pelo marcador SOF do JPEG. false se o arquivo nao parecer um JPEG.
bool jpegSize(const std::vector<unsigned char>& data, int& width, int& height)
{
    if (data.size() < 4 || data[0] != 0xFF || data[1] != 0xD8)
        return false;
    size_t pos = 2;
    while (pos + 4 <= data.size())
    {
        if (data[pos] != 0xFF)
            return false;
        unsigned char marker = data[pos + 1];
        if (marker == 0xFF)
        {
            pos++; // preenchimento
            continue;
        }
        if (marker == 0xD8 || marker == 0x01 || (marker >= 0xD0 && marker <= 0xD7))
        {
            pos += 2; // marcadores sem tamanho
            continue;
        }
        size_t length = ((size_t)data[pos + 2] << 8) | data[pos + 3];
        if (length < 2 || pos + 2 + length > data.size())
            return false;
        bool sof = marker >= 0xC0 && marker <= 0xCF && marker != 0xC4 && marker != 0xC8 && marker != 0xCC;
        if (sof)
        {
            if (length < 7)
                return false;
            height = (data[pos + 5] << 8) | data[pos + 6];
            width  = (data[pos + 7] << 8) | data[pos + 8];
            return true;
        }
        if (marker == 0xDA || marker == 0xD9)
            return false; // dados da imagem antes do SOF: invalido
        pos += 2 + length;
    }
    return false;
}

// Corta em NAME_MAX_CHARS letras (UTF-8) e troca controles por espaco.
std::string cleanName(const std::string& text)
{
    std::string out;
    size_t chars = 0;
    for (size_t i = 0; i < text.size();)
    {
        unsigned char c = (unsigned char)text[i];
        size_t len      = c < 0x80 ? 1 : (c >> 5) == 0x6 ? 2 : (c >> 4) == 0xE ? 3 : (c >> 3) == 0x1E ? 4 : 0;
        if (len == 0 || i + len > text.size())
            break; // UTF-8 quebrado: para aqui
        bool continuationOk = true;
        for (size_t k = 1; k < len; k++)
            if (((unsigned char)text[i + k] >> 6) != 0x2)
                continuationOk = false;
        if (!continuationOk)
            break;
        if (chars == NAME_MAX_CHARS)
            break;
        if (len == 1 && (c < 0x20 || c == 0x7F || c == '|'))
            out += ' ';
        else
            out.append(text, i, len);
        chars++;
        i += len;
    }
    size_t start = out.find_first_not_of(' ');
    if (start == std::string::npos)
        return "";
    size_t end = out.find_last_not_of(' ');
    return out.substr(start, end - start + 1);
}
} // namespace

std::string idOf(const AccountUid& uid)
{
    char text[33];
    std::snprintf(text, sizeof text, "%016llx%016llx", (unsigned long long)uid.uid[0], (unsigned long long)uid.uid[1]);
    return text;
}

bool parseId(const std::string& id, AccountUid& uid)
{
    if (id.size() != 32)
        return false;
    for (char c : id)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
            return false;
    uid.uid[0] = std::strtoull(id.substr(0, 16).c_str(), nullptr, 16);
    uid.uid[1] = std::strtoull(id.substr(16).c_str(), nullptr, 16);
    return accountUidIsValid(&uid);
}

std::vector<User> listUsers()
{
    std::vector<User> users;
    if (!openAccounts())
        return users;
    AccountUid uids[ACC_USER_LIST_SIZE] = {};
    s32 count                           = 0;
    if (R_SUCCEEDED(accountListAllUsers(uids, ACC_USER_LIST_SIZE, &count)))
    {
        for (s32 i = 0; i < count; i++)
        {
            if (!accountUidIsValid(&uids[i]))
                continue;
            User user;
            user.uid = uids[i];
            user.id  = idOf(uids[i]);
            AccountProfile accountProfile;
            if (R_SUCCEEDED(accountGetProfile(&accountProfile, uids[i])))
            {
                AccountProfileBase base = {};
                AccountUserData data    = {};
                if (R_SUCCEEDED(accountProfileGet(&accountProfile, &data, &base)))
                    user.accountName = std::string(base.nickname, strnlen(base.nickname, sizeof base.nickname));
                accountProfileClose(&accountProfile);
            }
            std::string own  = customName(user.id);
            user.customName  = !own.empty();
            user.name        = own.empty() ? user.accountName : own;
            user.customPhoto = hasCustomPhoto(user.id);
            users.push_back(std::move(user));
        }
    }
    accountExit();
    return users;
}

std::string customName(const std::string& id)
{
    return config::get("name." + id);
}

std::string setCustomName(const std::string& id, const std::string& name)
{
    std::string clean = cleanName(name);
    config::set("name." + id, clean);
    return clean;
}

std::string avatarPath(const std::string& id)
{
    return std::string(AVATARS_DIR) + id + ".jpg";
}

bool hasCustomPhoto(const std::string& id)
{
    return config::exists(avatarPath(id).c_str());
}

std::string saveCustomPhoto(const std::string& id, const std::vector<unsigned char>& jpeg)
{
    if (jpeg.empty() || jpeg.size() > AVATAR_MAX_BYTES)
        return "Foto grande demais";
    int width = 0, height = 0;
    if (!jpegSize(jpeg, width, height))
        return "A foto precisa ser JPEG";
    if (width <= 0 || height <= 0 || width > AVATAR_MAX_SIDE || height > AVATAR_MAX_SIDE)
        return "Foto grande demais";

    std::string path = avatarPath(id);
    updater::makeParentDirs(path);
    std::string temp = path + ".tmp";
    FILE* file       = std::fopen(temp.c_str(), "wb");
    if (!file)
        return "Nao foi possivel gravar no cartao";
    bool ok = std::fwrite(jpeg.data(), 1, jpeg.size(), file) == jpeg.size();
    ok      = std::fclose(file) == 0 && ok;
    if (!ok)
    {
        std::remove(temp.c_str());
        return "Nao foi possivel gravar no cartao";
    }
    std::remove(path.c_str());
    if (std::rename(temp.c_str(), path.c_str()) != 0)
    {
        std::remove(temp.c_str());
        return "Nao foi possivel gravar no cartao";
    }
    return "";
}

void removeCustomPhoto(const std::string& id)
{
    std::remove(avatarPath(id).c_str());
}

std::vector<unsigned char> loadPhoto(const AccountUid& uid)
{
    std::vector<unsigned char> data;
    std::string path = avatarPath(idOf(uid));
    if (FILE* file = std::fopen(path.c_str(), "rb"))
    {
        std::fseek(file, 0, SEEK_END);
        long size = std::ftell(file);
        std::fseek(file, 0, SEEK_SET);
        if (size > 0 && (size_t)size <= AVATAR_MAX_BYTES)
        {
            data.resize((size_t)size);
            if (std::fread(data.data(), 1, data.size(), file) != data.size())
                data.clear();
        }
        std::fclose(file);
        if (!data.empty())
            return data;
    }

    if (!openAccounts())
        return data;
    AccountProfile accountProfile;
    if (R_SUCCEEDED(accountGetProfile(&accountProfile, uid)))
    {
        u32 size = 0;
        if (R_SUCCEEDED(accountProfileGetImageSize(&accountProfile, &size)) && size > 0 && size < AVATAR_MAX_BYTES)
        {
            data.resize(size);
            u32 actual = 0;
            if (R_SUCCEEDED(accountProfileLoadImage(&accountProfile, data.data(), size, &actual)) && actual <= size)
                data.resize(actual);
            else
                data.clear();
        }
        accountProfileClose(&accountProfile);
    }
    accountExit();
    return data;
}

} // namespace profile
