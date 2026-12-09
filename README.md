# Switch Home

Launcher (HOME menu) para Nintendo Switch com Atmosphère: moderno, minimalista e em português, sem as partes online (NSO, News, eShop).

Feito em C++ com [libnx](https://github.com/switchbrew/libnx) e [borealis](https://github.com/natinusala/borealis).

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
git clone --recursive https://github.com/luizfbalves/switch-home
cmake -S switch-home -B switch-home/build -DCMAKE_TOOLCHAIN_FILE=$DEVKITPRO/cmake/Switch.cmake
cmake --build switch-home/build --target release        # exefs.nsp + romfs.bin
cmake --build switch-home/build --target switch-home.nro # versão homebrew para testar pelo hbmenu
```

Os ajustes do Switch Home no borealis ficam em `patches/` e são aplicados automaticamente pelo CMake.

## Publicar uma versão

```sh
git tag v0.4.0 && git push origin v0.4.0
```

O GitHub Actions compila e cria o Release com `exefs.nsp`, `romfs.bin` e `switch-home-sd.zip`.
