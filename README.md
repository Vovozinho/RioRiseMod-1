# RioRiseMod - COALA_2026

Painel/mod Android para Rio Rise (projeto fonte completo, pronto para compilar em APK).

## O que vem pronto
- **Key embutida**: `COALA_2026` (já no app e no `config.json`)
- **Fluxo direto**: abre o app, concede "Exibir sobre outros apps", o overlay sobe e o jogo é lançado automaticamente
- **Overlay flutuante**: Dinheiro Infinito, Aimbot, ESP, Speed, FOV, Smooth, Reload config, Fechar
- **Motor nativo (C++/JNI)**: lê `config.json`, resolve lib base via `/proc/self/maps`, scan de pattern, `process_vm_readv/writev`, loop de patch para money/speed
- **Config**: `app/src/main/assets/config.json` (copiado para `/sdcard/RioRiseMod/config.json` ao abrir)

## Instalação (usuário final)
1. Baixe o APK gerado pelo GitHub Actions (artifact `RioRiseMod-debug-apk`).
2. Instale o APK no Android.
3. Abra o **RioRiseMod**.
4. Quando pedir, conceda **Exibir sobre outros apps** (e Notificações no Android 13+).
5. Pronto: o menu aparece e o Rio Rise é aberto automaticamente.

## Gerar APK (sem Android Studio)
1. Suba esta pasta `RioRiseMod` para um repositório GitHub.
2. Aba **Actions** > **Build RioRiseMod APK** > **Run workflow**.
3. Baixe o artifact `RioRiseMod-debug-apk`.

## Build local
```bash
./gradlew :app:assembleDebug
```
Saída: `app/build/outputs/apk/debug/app-debug.apk`  
Requer JDK 17, Android SDK 34, NDK 26.1.10909125, CMake 3.22.1.

## Config / Calibração
Edite `/sdcard/RioRiseMod/config.json` no dispositivo:
- `game_package`: pacote do jogo
- `target_lib`: `libil2cpp.so` ou `libunity.so`
- `patterns` e `offsets`: por versão do jogo (dump/IDA/Ghidra/Il2CppDumper)

## Limites técnicos (importante)
- **Leitura/escrita de memória de outro processo** no Android normalmente requer **root** ou estratégia de injeção/patch interno. Sem isso, o overlay/UI funciona, mas patches em processo externo podem não aplicar.
- **Aimbot/ESP completos** dependem de entity list + view matrix + world-to-screen calibrados para a versão atual do jogo. O projeto já traz a base/config/loop; offsets precisam ser preenchidos.
- **Offsets/patterns mudam por update**. Se o jogo atualizar, recalibre o `config.json`.

## Estrutura
- `app/src/main/java/com/zeronex/riorise/` - MainActivity, OverlayService, NativeBridge
- `app/src/main/cpp/native-lib.cpp` - motor nativo
- `app/src/main/assets/config.json` - config padrão com key COALA_2026
- `.github/workflows/build-apk.yml` - CI para gerar APK
