# Switch Home

[English](README.md) | **Português**

Launcher (HOME menu) para Nintendo Switch com Atmosphère. Substitui o qlaunch: lista jogos e homebrews, abre o hbmenu e mostra o que está rodando no console. Interface em português e inglês, sem eShop, News e NSO.

Site: **https://eqnx-emu.github.io/switch-home/**

![Aba Jogos do Switch Home](https://eqnx-emu.github.io/switch-home/img/games.jpg)

Feito em C++ com [libnx](https://github.com/switchbrew/libnx) e [borealis](https://github.com/natinusala/borealis).

## O que tem

- **Jogos e homebrews** em abas separadas, com ordem própria e pastas.
- **Temas** claro, escuro ou automático por horário, com música de fundo opcional.
- **Perfil próprio**: nome e foto só no Switch Home.
- **Ajustes pelo celular**: o item Celular mostra um QR code; troque foto, nome e tema pelo navegador.
- **Tela de bloqueio** com o jogo pausado, Wi-Fi e bateria.
- **Sistema**: hbmenu, controles, usuário, Mii, ajustes, energia e dados do console.
- **Módulos**: sysmodules em execução, RAM de cada um e liga/desliga no boot.
- **Atualização** direto do GitHub (veja abaixo).
- **Loja** fixa na aba de homebrews: veja, instale, atualize e remova apps do catálogo da Homebrew App Store.
- Funciona com controle e com a tela de toque.

## Instalação

1. Baixe `switch-home-sd.zip` do [último Release](../../releases/latest).
2. Extraia na raiz do cartão SD. Ele cria:
   - `atmosphere/contents/0100000000001000/exefs.nsp`: o programa, que substitui o HOME oficial (qlaunch).
   - `switch/switch-home/romfs.bin`: fontes, shaders e imagens.
3. Reinicie o console.

**Para voltar ao HOME oficial:** apague a pasta `atmosphere/contents/0100000000001000` e reinicie.

## Atualização (OTA)

Em **Sistema > Atualizar**, o Switch Home consulta o último Release deste repositório. Se houver versão nova, ele:

1. Baixa `exefs.nsp` e `romfs.bin`.
2. Confere os dois arquivos.
3. Guarda o HOME atual em `exefs.nsp.bak`.
4. Reinicia o console.

Ao abrir, ele também confere em silêncio e avisa quando há versão nova.

**Para voltar à versão anterior:** apague `exefs.nsp` e renomeie `exefs.nsp.bak` para `exefs.nsp`.

## Build

Requer devkitPro com `switch-dev`, `switch-curl`, `switch-glm` e `uam`.

```sh
git clone --recursive https://github.com/eqnx-emu/switch-home
cmake -S switch-home -B switch-home/build -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build switch-home/build --target release        # exefs.nsp + romfs.bin
cmake --build switch-home/build --target switch-home.nro # versão homebrew para testar pelo hbmenu
```

Os ajustes do Switch Home no borealis ficam em `patches/` e são aplicados automaticamente pelo CMake.

## Publicar uma versão

```sh
git tag v0.6.0 && git push origin v0.6.0
```

O GitHub Actions compila e cria o Release com `exefs.nsp`, `romfs.bin` e `switch-home-sd.zip`.

## Site

O site fica na branch `gh-pages` e é publicado pelo GitHub Pages.

## Licença

O Switch Home é software livre sob a [GNU GPL v3](LICENSE). O borealis é Apache-2.0 e o nx-hbloader é ISC (veja `loader/LICENSE-nx-hbloader.md`).

A loja usa o catálogo da [Homebrew App Store](https://hb-app.store), do [fortheusers](https://github.com/fortheusers); o logo é deles e aparece para creditar a fonte. O Switch Home não tem vínculo com esse projeto.

---

Projeto independente, sem ligação com a Nintendo.
