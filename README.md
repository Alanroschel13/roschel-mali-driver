# Roschel Mali Driver

Driver gráfico Vulkan para GPUs Arm Mali, de Alan Roschel. Feito para o POCO X6 Pro (Dimensity 8300 Ultra, Mali-G615 MC6) e para emuladores que aceitam driver personalizado. Não precisa de root.

*A Vulkan driver for Arm Mali GPUs that sits on top of the phone's own Arm driver, for Android emulators that accept a custom GPU driver.*

## Como ele funciona

O emulador abre este driver, e ele abre o driver da Arm que já está no celular. O que o jogo pede passa por aqui antes de chegar à GPU, e é nesse caminho que entram as correções e acelerações. Quem traduz os shaders para a GPU continua sendo o driver da Arm.

## Estado

| Etapa | Situação |
|---|---|
| Abrir por cima do driver da Arm, reconhecer a GPU, gravar o log | Pronto na 0.1.0, falta testar no celular |
| Texturas BC, que a Mali não lê | A fazer |
| Juntar passes seguidos na mesma imagem | A fazer |
| Manter a compressão das telas (AFBC) | A fazer |
| Evitar cópias e gravações de profundidade inúteis | A fazer |

Cada aceleração entra sozinha e só fica se o log do celular mostrar ganho.

## Instalar

1. Baixe o `.zip` em [Releases](../../releases). Não descompacte.
2. No emulador, abra a opção de driver de GPU personalizado e escolha o `.zip`.
3. Abra um jogo. Se der tela preta ou fechar, volte para o driver do sistema.

## O log

A cada execução ele grava `roschel-<app>-<data>.log` na pasta Download. Se o Android não deixar, grava em `Android/data/<app>/files`. O arquivo tem o nome do app, a GPU, os números de cada 5 segundos e os erros. Ele não é enviado a lugar nenhum.

## Compilar

    sh scripts/test.sh                                   # testa no computador (Mesa, glslang, cabeçalhos do Vulkan)
    ANDROID_NDK_HOME=<ndk> sh scripts/build_android.sh   # gera o .zip

O número em `VERSION` é a versão: quando ele muda na `main`, o GitHub publica.
