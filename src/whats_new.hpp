#pragma once
// Notas de versao do Switch Home e o dialogo "Novidades".
// As notas ficam no codigo (whats_new.cpp): funcionam sem internet e chegam junto com o
// exefs.nsp, sem depender do romfs.bin nem do texto do Release no GitHub.

#include <string>
#include <vector>

namespace whats_new
{

struct Notes
{
    std::string version;
    std::string date; // dd/mm/aaaa; vazio enquanto a versao nao foi publicada
    std::vector<std::string> added;
    std::vector<std::string> fixed;
};

// Todas as versoes, da mais nova para a mais antiga.
const std::vector<Notes>& all();

// Mostra o dialogo uma vez depois de uma atualizacao (so como HOME): as versoes depois da
// ultima vista ate a atual. Marca a atual como vista. Nao faz nada se nao houver notas.
void showAfterUpdate();

// true se showAfterUpdate() teria algo a mostrar.
bool hasPending();

// Configuracoes > Novidades: todas as versoes.
void showAll();

} // namespace whats_new
