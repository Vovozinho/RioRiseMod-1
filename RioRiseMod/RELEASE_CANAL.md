# Como publicar no teu canal (sem Android/PC SDK)

## Opção A (recomendada): GitHub Actions
1. Crie repo no GitHub e suba esta pasta `RioRiseMod/`.
2. No repo: **Actions** > **Build RioRiseMod APK** > **Run workflow**.
3. Aguarde o build. Baixe o artifact **RioRiseMod-debug-apk** (contém `app-debug.apk`).
4. Publique o `.apk` no teu canal.

## Opção B: build local
```bash
cd RioRiseMod
./gradlew :app:assembleDebug
```
APK em: `app/build/outputs/apk/debug/app-debug.apk`

## Checklist antes de postar
- Key embutida: **COALA_2026**.
- App pede permissão de overlay ao abrir e inicia direto (abre overlay + tenta abrir Rio Rise).
- Lembre no post: offsets/patterns do `config.json` mudam por versão do jogo; patch em memória de outro processo pode exigir root.

## Notas para o vídeo/post
- “Baixe o APK, instale, abra, conceda ‘Exibir sobre outros apps’, pronto.”
- Mostrar: abrir app -> permissão -> menu overlay -> toggles -> abrir jogo.
