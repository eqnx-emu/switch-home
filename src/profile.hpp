#pragma once
// Nome e foto de cada usuario so no Switch Home (a conta do console nao muda).
//   foto: sdmc:/switch/switch-home/avatars/<id>.jpg
//   nome: config.ini, chave name.<id>
// <id> = uid da conta em 32 hex. Tudo aqui pode rodar fora da thread da interface.

#include <cstdint>
#include <string>
#include <vector>
#include <switch.h>

namespace profile
{

// Limites: o nome cabe no topo da HOME; a foto e pequena (o celular manda 256x256).
inline constexpr size_t NAME_MAX_CHARS   = 12;
inline constexpr size_t AVATAR_MAX_BYTES = 512 * 1024;
inline constexpr int AVATAR_MAX_SIDE     = 1024;

std::string idOf(const AccountUid& uid);
bool parseId(const std::string& id, AccountUid& uid);

struct User
{
    AccountUid uid {};
    std::string id;
    std::string accountName; // apelido da conta do console
    std::string name;        // nome mostrado (proprio ou da conta)
    bool customName  = false;
    bool customPhoto = false;
};

// Usuarios do console (ate 8). Vazio se o servico de contas falhar.
std::vector<User> listUsers();

// Nome proprio ("" = usa o da conta).
std::string customName(const std::string& id);
// Limpa o texto (sem quebras de linha, ate NAME_MAX_CHARS letras). "" apaga o nome proprio.
// Retorna o nome gravado.
std::string setCustomName(const std::string& id, const std::string& name);

std::string avatarPath(const std::string& id);
bool hasCustomPhoto(const std::string& id);
// Grava a foto propria. Aceita so JPEG de ate AVATAR_MAX_BYTES e AVATAR_MAX_SIDE px
// por lado (uma imagem enorme estouraria a memoria da HOME ao decodificar).
// Retorna "" ou a mensagem de erro.
std::string saveCustomPhoto(const std::string& id, const std::vector<unsigned char>& jpeg);
void removeCustomPhoto(const std::string& id);
// Foto propria se houver, senao a da conta. Vazio se nao houver nenhuma.
std::vector<unsigned char> loadPhoto(const AccountUid& uid);

} // namespace profile
