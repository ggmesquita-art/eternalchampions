# ROADMAP.md — Eternal Champions Recomp (v3.0)

> **Baseline:** `v1.0.2` → **`v2.0.0`** (`eternalchampions@58e84a4` · `segagenesisrecomp@bfdad8c`, branch `eternalchampions` — Trilhas `R`, `I` + `I3.5`/B1, `F3`, `F4.1–F4.2` e `H1–H5` concluídas).
> **Fila executável ativa:** [`TASK.md`](TASK.md) · **Arquitetura base:** [`docs/DESIGN.md`](docs/DESIGN.md) · **Alta taxa / FrameGen:** [`docs/FRAMEGEN_ROADMAP.md`](docs/FRAMEGEN_ROADMAP.md).
> **Foco estratégico:** após consolidar **SDL3 + `SDL_gpu`** (Direct3D 12, Vulkan e Metal), apresentação em alta taxa (Optical Flow GPU & VDP) e HUD/QoL da **`v2.0.0`**, fechar as pendências abertas (`B1`, `L7.QA`), validar Metal em hardware macOS e avaliar extensões externas (`I4` / `X4` / `X3`).

---

## 1. Linha de Base Consolidada (`v1.0.2` — Concluído e Validado)

| Marco / Trilha | Escopo Entregue | Estado | Referência / Evidência |
|---|---|---|---|
| **M0–M1** | Setup, `vasm` 1.9d, Ghidra/REA, disassembly byte-a-byte da ROM US `GM MK-1145 -00` (SHA-256 `6d8bdaf8...`, CRC32 `0x48F1A42E`) | ✅ Concluído | `tools/verify.py`, `disasm/` |
| **M2–M3** | Recompilação estática nativa (`EternalChampionsRecomp`) + harness determinístico `.ecm` (`17/17` filmes) | ✅ Concluído | `det=0/65536`, `misses=(0,0,0,0)`, `png_eq=True` |
| **M4–M6 / GW** | Widescreen `16:9` / `21:9` / `32:9` / `fit`, parallax nas bordas, hooks passivos de sub-sprites descartados, snapshot na linha 0 | ✅ Concluído | [`game/ec_video.c`](game/ec_video.c), [`docs/widescreen.md`](docs/widescreen.md) |
| **M7 / N1–N3 / G1–G4.2** | B+ neural v1/v2/v3 (`v3_fast`, `v3_hq`, `v3_hq_janai`) em GL Compute (`1,87–6,31 ms` p50 em RTX 5060 Ti) + CUDA ORT fallback; Modo C AnimeSharp/Flux (`--hd-mode off\|planes\|all`) com de-dither | ✅ Concluído | [`neural/infer/ec_bplus_gl.c`](neural/infer/ec_bplus_gl.c), [`game/ec_hd.c`](game/ec_hd.c), [`docs/modo_c_planos.md`](docs/modo_c_planos.md) |
| **Trilha S (S1–S3)** | Cadeia multi-pass RetroArch `.glslp` + `.glsl` em OpenGL + 5 presets curados sem CRT (`remaster-{crisp,hq,smooth}`, `lite-{scalefx,superxbr}`) | ✅ Concluído | [`game/ec_shader_chain.c`](game/ec_shader_chain.c), [`assets/shaders/presets/`](assets/shaders/presets/) |
| **Trilha A (A1–A5.4)** | Síntese SoundFont2 em tempo real (`TinySoundFont`), catálogo por hash de 52 patches FM (`voices.toml`), `audio_mixer_set_audition` por canal, DSP custo-zero, 17 MIDIs extraídos | ✅ Concluído | [`game/ec_audio.c`](game/ec_audio.c), [`docs/audio_remaster_architecture.md`](docs/audio_remaster_architecture.md) *(validação final em `A5.5`)* |
| **Launcher L0–L7 & Releases** | Frontend C++17 (`EternalChampions`), esquema declarativo (`settings.ini`), arte da ROM, Estúdio de Remaster integrado, instaladores Windows (Inno Setup), Linux (`.deb`/`.tar.gz`) e macOS (`.app` com `libSDL3.dylib`) | ✅ Concluído | [`launcher/PLAN.md`](launcher/PLAN.md), [`docs/LAUNCHER.md`](docs/LAUNCHER.md), [`packaging/`](packaging/) *(QA manual aberta)* |
| **M10 / F1–F2** | `--unlock-boss` (EC jogável + troca de forma), Overkills do Santuário (vitral corrigido) e Holo-Trainer (falta só som), `--help`, `F12` screenshot, Save V2 portátil | ✅ Concluído | [`game/ec_boss.c`](game/ec_boss.c), [`docs/CONFIGURATION_AND_CLI.md`](docs/CONFIGURATION_AND_CLI.md) |

### Invariantes inegociáveis do projeto
1. **Gameplay e física intocados:** nenhuma alteração gráfica, shader, áudio ou apresentação pode alterar a simulação 68000/Z80 — todo avanço exige `det=0/65536`, `misses=(0,0,0,0)` e `wram_diff=0/65536`.
2. **Jogo base 100% autêntico por padrão:** todos os recursos de remasterização (`--widescreen`, B+, Modo C, shaders, áudio remasterizado, `--unlock-boss`) são **opt-in**, com fallback seguro para modo nativo/software em ambientes headless.
3. **Sem motor paralelo de gameplay:** todo pós-processamento ou camada de apresentação lê exclusivamente o estado passivo do VDP/WRAM/hooks passivos, sem duplicar lógica de câmera ou hitboxes.

---

## 2. Visão Geral das Frentes (`v1.x` → `v3.0`)

```
 [Fase 1: Fechamento v1.x & Quick Wins]
   A5.5 (áudio 17 BGMs/SFX) ──► X1 (Lossless Scaling) ──► B1 (bugfixes) / L7.QA
                                          │
                                          ▼
 [Fase 2: Trilha R — SDL3 + SDL_gpu (D3D12 / Vulkan / Metal)]
   R0 (CMake/SDL3/shadercross) ─► R1 (Port SDL2→SDL3 Runner+Launcher)
                                          │
                                          ▼
   R2 (SDL_CreateGPURenderer + --video-backend) ─► R3 (B+ HLSL Compute)
                                          │
                                          ▼
   R4 (Modo C SDL_gpu) ─► R5 (Shaders .slangp SDL_gpu) ─► R6 (Matriz Win/Linux/Mac + v2.0)
                                          │
                                          ▼
 [Fase 3: Alta Taxa 120/144 Hz]
   X2 (NVIDIA Smooth Motion) ──► I0–I3, I5 (Interpolação nativa) ──► [I4 / X4 / X3 condicional]
                                          │
                                          ▼
 [Fase 4: Trilha F — Polimento & Backlog]
   F3 (Pause → Menu) ──► F4 (State 14 1P, stall DMA, movelists, G3.3, Sega CD M8)
                                          │
                                          ▼
 [Fase 5: Trilha H — HUD de Combate (Nomes dos Personagens)]
   H1 (Auditoria HUD/WRAM/gemas) ─► H2 (Módulo ec_hud_names + fonte 5×7)
                                          │
                                          ▼
   H3 (Integração 4:3/WS/Interp/B+/FG) ─► H4 (CLI/INI/Launcher opt-in) ─► H5 (Validação visual + 17/17)
```

---

## 3. Detalhamento das Frentes Ativas

### Fase 1 — Fechamento da `v1.x` & Quick Wins
- **A5.5 — Validação final do remaster de áudio:** validar fim-a-fim os 17 BGMs + luta real com SFX nos 4 modos (`off`, `dsp`, `hybrid`, `ost`), garantindo `wram_diff=0/65536`, ausência de clipping patológico e zero notas presas após `pause`, `--turbo` e `LOAD_STATE`, além de consolidar pendências de `voices.toml`/SoundFont.
- **X1 — Lossless Scaling (LSFG):** adicionar ajuste rápido no launcher (`fullscreen=1` Sem borda + `presentation_rate=0`) e guia operacional em [`docs/LAUNCHER.md`](docs/LAUNCHER.md) sem alterar o código do jogo. Medição física *click-to-photon* (PresentMon / câmera 240 fps) fica registrada como validação manual com o app instalado.
- **B1 — Bugfixes abertos ([`docs/BUG_QUEUE.md`](docs/BUG_QUEUE.md)):** investigar/corrigir sprites dos dois ECs no Round 1 do Trident (`T4`), definir o SFX do disparo do Overkill do Holo-Trainer, reproduzir eventual falha no Overkill da Jetta e encerrar a validação interativa do 1º load de save (`T3`).
- **L7.QA — QA manual do launcher:** testar fluxos interativos em 1080p/1440p/4K com controles físicos (Xbox/PlayStation), diálogos nativos, cancelamento/timeout da pré-visualização e toasts de erro de gravação.

### Fase 2 — Trilha R: Renderização SDL3 + `SDL_gpu` (Direct3D 12, Vulkan e Metal)
Substitui os passos `V0`–`V7` de [`docs/FRAMEGEN_ROADMAP.md`](docs/FRAMEGEN_ROADMAP.md) por uma única camada moderna sobre **SDL 3.4+ (`SDL_CreateGPURenderer` + `SDL_GPUDevice`)**, unificando **Direct3D 12** (Windows), **Vulkan** (Windows/Linux) e **Metal** (macOS Apple Silicon/Intel) sem manter 4 implementações separadas nem interop frágil WGL/DXGI/Vulkan:
- **R0 — Toolchain & Empacotamento SDL3:** fixar tag de rollback SDL2 no repo principal e no submódulo `segagenesisrecomp`; integrar **SDL 3.4+** e **`SDL_shadercross`** no CMake (`build.cmd`, `build.sh`, `game/CMakeLists.txt`, `launcher/CMakeLists.txt`); atualizar pacotes (`packaging/{windows,linux,macos}`) — no Ubuntu 24.04 LTS não há `libsdl3-dev` no `apt` oficial, exigindo build via fonte/`FetchContent` e empacotamento da biblioteca no `.deb`/`.tar.gz`.
- **R1 — Port SDL2 → SDL3 (Runner + Launcher):** migrar os subsistemas SDL no runner (`main.c`, `audio.c` para `SDL_AudioStream`, `gamepad.c` para `SDL_Gamepad`, `input_map.c`, `host_window_events.h` usando `SDL_GetWindowProperties`, `host_wait.c`, `genesis_hd_gpu.c`) e no `launcher/src/` (`SDL_RenderTexture`, eventos, `SDL_StartTextInput(window)`, propriedades Win32); validar `17/17` no harness e todos os selftests do launcher.
- **R2 — `SDL_CreateGPURenderer` + Seletor de Backend:** substituir o caminho forçado `"opengl"` por `SDL_CreateGPURenderer(device, window)` com seleção `--video-backend auto|d3d12|vulkan|metal|software` e `[video] backend` no `settings.ini`, preservando fallback automático em `SDL_VIDEODRIVER=dummy`/`offscreen`, logging `[VIDEO] gpu_driver=...` e entrega via `SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER` dentro do contrato `GameVideo::present_gpu`.
- **R3 — B+ Neural em `SDL_gpu` Compute (`ec_bplus_gpu.{h,c}`):** portar o pré-dither (`cbod`/`both`) e o kernel ESPCN com *register tiling* (`PXW=8`) para **HLSL** único compilado em *build time* via `SDL_shadercross` → SPIR-V (Vulkan), DXIL (D3D12) e MSL (Metal), executando via `SDL_BeginGPUComputePass` com os mesmos pesos `.bin`. Critério: diferença máxima `≤ 1 LSB` contra o B+ GL atual e p50 `≤` referência GL (`≤ 6,4 ms` em v3 HQ widescreen fit).
- **R4 — Modo C em `SDL_gpu` (`ec_hd.c`):** portar a composição de planos/sprites 4× e o de-dither de pseudo-transparência para render passes `SDL_gpu` (`SDL_GPUTexture`), mantendo o mapa por pixel e critérios `≤ 1 LSB` nas capturas de [`docs/modo_c_planos.md`](docs/modo_c_planos.md).
- **R5 — Cadeia de Shaders `.slangp` em `SDL_gpu`:** migrar os 5 presets oficiais de `.glslp` para **`.slangp`/`.slang`** (`libretro/slang-shaders`, compatíveis por nome de `#pragma parameter`), pré-compilar os shaders oficiais e usar `SDL_shadercross` para presets externos do usuário; adaptar `launcher/src/schema.cpp` e `shader_params.cpp`.
- **R6 — Validação Multi-Backend & Release `v2.0`:** testar matriz `{D3D12, Vulkan, Metal}` × `{nativo, B+, Modo C, shaders, widescreen 16:9/21:9}`, validar B+ + Modo C + shaders funcionando em **macOS Apple Silicon (Metal)**, atualizar `README.md` / `docs/CONFIGURATION_AND_CLI.md` / `docs/LAUNCHER.md` e remover o acoplamento legado ao OpenGL 4.3 após paridade comprovada.

### Fase 3 — Fluidez 120/144 Hz (Trilhas X2 & I)
- **X2 — NVIDIA Smooth Motion:** validar engate nativo no driver NVIDIA sobre apresentação D3D12/Vulkan do `SDL_gpu` (RTX 5060 Ti), medir latência e comportamento em sprites com flicker 30 Hz, e documentar no launcher.
- **I0–I3, I5 — Interpolação Nativa:** implementar o contrato já previsto em [`segagenesisrecomp/runner/game_video.h`](segagenesisrecomp/runner/game_video.h#L68-L81) (`presentation_capture`, `interpolate(phase)`, `presentation_reset`, `presentation_state_save/load`):
  - `I0`: liberar `presentation_rate > 0` com `present_gpu` ativo e validar orçamento por frame;
  - `I1`: captura *double-buffered* do estado VDP por tick (`≤ 0,1 ms`);
  - `I2`: interpolação modular de câmera/planos e *line-scroll* de chão com detecção de descontinuidade;
  - `I3`: rastreamento de metasprites na SAT sem interpolar alfa de flicker 30 Hz;
  - `I5`: opção "Suavização de movimento" no launcher com aviso de +1 tick de latência (desligada em netplay/turbo/`--runtime-uncapped`).
- **I3.5 — FrameGen Optical Flow em `SDL_gpu` (Opção B1):** pipeline compute HLSL/MSL dedicado ([`game/ec_framegen.h`](game/ec_framegen.h), [`game/ec_framegen.c`](game/ec_framegen.c), shaders `fg_{luma_down,flow_search,flow_smooth,warp}.{hlsl,metal}`) ativado por `--framegen flow|vdp` / `EC_FRAMEGEN` / `[ec.video] framegen`, com proteção da faixa HUD superior (`u_hud_top = 36/224`).
- **I4 / X4 / X3 *(condicional / futuro)*:** exportação de vetores de movimento + profundidade sintética (`RG16F`) e integração FSR 3.1 FG / Optiscaler dependem de exposição estável de handles nativos DX12/Vulkan no `SDL_gpu` ou wrapper fino dedicado após estabilização da Trilha R.

### Fase 4 — Trilha F: Polimento & Backlog
- **F3 — PAUSE → Sair para o Menu:** mini-menu seguro (`RESUME / EXIT TO MENU`) no `Main_PauseLoop` via hook nativo sem patch na ROM.
- **F4 — Backlog pontual:** auditar fluxo 1P original do State 14 e stall DMA `3402866`; extração de movelists em `docs/movements/`; `G3.3` (alfa suave em sprites Modo C, opcional); `G4.3` (Modo B widescreen, adiado por baixo custo do B+); `M8` Sega CD (*Challenge from the Dark Side*, adiado).

### Fase 5 — Trilha H: Nomes dos Personagens Abaixo da Barra de Energia
- **Objetivo:** exibir os nomes de P1 e P2 diretamente abaixo das barras de energia durante lutas ativas, como camada *host-only* 100% passiva (zero escrita em WRAM/VRAM, `det=0/65536`, `wram_diff=0/65536`), **opt-in** (`default=off` em `--no-settings` para preservar `png_eq=True` no harness).
- **Dados & Geometria verificados no código:**
  - **Estado & visibilidade:** arena ativa (`ec_is_arena_state()`, `$FD64` em `{14, 15, 17..27}`), display VDP ligado (`reg[1] & 0x40`), barras de vida fisicamente presentes no shadow SAT reservado do HUD em WRAM (`$DF7E`, slots `0..min($DF7A-1,16)`, `sy` em `[10,20]`, P1 `sx` em `[20,150]`, P2 `sx` em `[170,300]`) + CRAM não-preta (oculta automaticamente em telas pretas, transições e overkills como `$9C7C=1`, onde `$DF7A` permanece `17` mas os sprites de barra no `$DF7E` vão a `0/0`).
  - **Identificação dos lutadores:** `$9CBE` (P1) / `$9CBC` (P2) e structs ativos `$AB86` / `$AA52` (`+$40` `obj_id` via `dat_C124`; `+$6C` é `0x0182/0x0183` de slot) mapeando os 10 lutadores (`0=SHADOW`, `1=RAX`, `2=BLADE`, `3=JETTA`, `4=SLASH`, `5=TRIDENT`, `6=XAVIER`, `7=MIDKNIGHT`, `8=LARCEN`, `9=ETERNAL CHAMPION`) + suporte às 5 formas do Eternal Champion via getter *read-only* `ec_boss_get_form(slot)` (`Base`, `DRAGON`, `FALCON`, `SHARK`, `TIGER`) quando `--unlock-boss` estiver ativo.
  - **Geometria nativa (`320×224`, ancorada em `left = (width - 320) / 2` em widescreen):** barra P1 em `x = 30..137`, barra P2 em `x = 185..292`, ambas em `y = 13..20` (`108×8 px`). Faixa de texto proposta em `y = 23..30` (com contorno 1 px em `y = 22..31`), alinhada à esquerda sob a barra P1 (`x = left + 30`) e à direita sob a barra P2 (`x = left + 292 - text_w`), inteiramente dentro da banda HUD protegida pelo FrameGen Optical Flow (`u_hud_top = 36/224`). Auditado em `H1`: vitórias multi-round (`MATCH 2 / 1 TO 0`, centralizado) e placar do Holo-Trainer (`00050`, centralizado sob o timer) não colidem com `y = 22..31` sob `x = 30..137` / `x = 185..292`.
  - **Renderização & compatibilidade:** módulo dedicado `game/ec_hud_names.{h,c}` injetado em `ec_video_overlay_scanline()` ([`game/ec_video.c`](game/ec_video.c)) e replicado nos subquadros de `ec_interp_render()` ([`game/ec_interp.c`](game/ec_interp.c)), garantindo suporte automático em 4:3, Widescreen (`16:9`/`21:9`/`32:9`/`fit`), B+, Modo C, shaders `.slangp`, FrameGen (`flow`/`vdp`), software e headless. Tipografia pixel 5×7 caixa alta completa (`A–Z`, `0–9`, `-`, `:`, espaço) com contorno preto 1 px e preenchimento dourado/marfim de alto contraste.
  - **Exposição opt-in:** `--hud-names` / `--no-hud-names`, `EC_HUD_NAMES=0|1`, `[ec.video] hud_names = 0|1` em `settings.ini` e toggle dedicado no launcher ([`launcher/src/schema.cpp`](launcher/src/schema.cpp), [`launcher/src/screens/settings_screens.cpp`](launcher/src/screens/settings_screens.cpp), [`docs/CONFIGURATION_AND_CLI.md`](docs/CONFIGURATION_AND_CLI.md), [`docs/LAUNCHER.md`](docs/LAUNCHER.md)).

### Fase 6 — Trilha P (`v2.0.1`): Otimização Optical Flow & Compatibilidade Multiplataforma
- **Baseline macOS (`v2.0.0`, Apple M5 / Metal):** validados `B+ v3_hq + Modo C` em `16:9` (`3449` quadros, `fallback=0`, `plane_hd=62.7% px`, `output=1424x896`); no modo `--framegen flow`, o bottleneck de compute foi diagnosticado em `1,26` apresentações/tick (`ticks=1451 presents=1835`, `L0=356x224`) por excesso de leituras por software (`sample_dst_bilerp` / `sample_bilerp`).
- **P1 — Otimização Optical Flow GPU:** limitar `L0 <= 256` px de largura (`FG_LEVELS = 3`), cachear o patch `3×3` de `u_src` uma única vez, usar busca em grade inteira no `fg_flow_search.{hlsl,metal}` (`radius=1` no `L0`) e amostragem bilinear em hardware (`SDL_GPUSampler` + `SampleLevel`/Metal `sample`) no `fg_warp.{hlsl,metal}` (~30–40× menos leituras de textura).
- **P2 — Remoção de `Float16` (`cs_6_2`) no Vulkan:** converter `bplus_conv3x3.hlsl` de `half4` → `float4` com perfil `cs_6_0` para eliminar `OpCapability Float16` em drivers Vulkan estritos no Linux, mantendo `.metal` em `half4` nativo para macOS.
- **P3 — Fallback `flow → vdp` & Aliases CLI/ENV:** acionar fallback automático para interpolação VDP em backends sem `SDL_gpu` (`opengl`/`software`) e resolver aliases (`v3_hq`, `v3_fast`, `animesharp`, `flux`, etc.) em `--bplus-model` / `EC_BPLUS_MODEL` e `--hd-manifest` / `EC_HD_MANIFEST`.
- **P4 — Sincronia `--help`:** incluir `--rom`, `--presentation-rate`, `--no-settings`, `--no-live-input` e corrigir `--interlace-display` (`tv, raw`) e `--pacing` (`fiber, accurate`).
- **P5 — Validação multi-backend:** build limpo (`.\build.cmd`), D3D12 + Vulkan (`EC_GPU_DEBUG=1`), fallback OpenGL `120 Hz`, `--help`, `--selftest-ini` e regressão no harness.

---

## 4. Decisões Arquiteturais Registradas

1. **SDL 3.4+ (`SDL_gpu` + `SDL_CreateGPURenderer`) substitui `V0`–`V7` por APIs isoladas:** em vez de escrever e manter backends distintos para D3D11, D3D12, Vulkan e Metal com interop GL↔DX/VK, a migração unificada para `SDL_gpu` resolve Windows (D3D12/Vulkan), Linux (Vulkan) e macOS (Metal) em um único código, mantendo o contrato `GameVideo` intacto. Os presets RetroArch evoluem de `.glslp` para `.slangp` com suporte de tradução por `SDL_shadercross`.
2. **Pseudo-3D estilo 3dSen / `3DPLAN.md` descartado (e Diorama 2.5D fora de escopo por enquanto):**
   - [`3DPLAN.md`](3DPLAN.md) reúne técnicas de SGDK/68000 (sprite stacking em SAT de 80 entradas, LUTs de projeção sem FPU) para desenvolver jogos novos no hardware original — inaplicáveis ao renderer nativo em GPU do Eternal Champions Recomp.
   - Replicar o estilo literal do **3dSen** (extrusão voxel 3D + rotação livre de câmera) é **desaconselhado**: exige perfis manuais por sprite (inviável com milhares de frames orgânicos de lutadores via DMA), achata membros em "recortes rígidos", sofre dupla distorção sobre o *line-scroll* de chão das arenas (`$D84E+$36`) e compromete a leitura de distância/hitboxes.
   - Um **Diorama 2.5D / HD-2D** usando a separação de camadas já existente em [`game/ec_video.c`](game/ec_video.c) e [`game/ec_hd.c`](game/ec_hd.c) é tecnicamente viável após `SDL_gpu`, mas fica **deliberadamente fora de escopo por enquanto** por decisão do projeto.

---

## 5. Portões de Validação Comuns

Toda alteração em código C/C++ ou CMake exige:
1. Build limpo: `.\build.cmd` → `=== BUILD_OK === build\EternalChampionsRecomp.exe` (e `./build.sh` quando validando Linux/macOS).
2. Selftests do launcher (quando alterado): `.\build\EternalChampions.exe --selftest-ini`, `--selftest-studio` e `.\build\remaster_core_selftest.exe`.
3. Determinismo do jogo: `python harness\ec_harness.py --quick --native build\EternalChampionsRecomp.exe` em iterações e suíte `17/17` no fechamento de cada etapa com `det=0/65536`, `misses=(0,0,0,0)` e `wram_diff=0/65536` (restaurando `git checkout -- docs/frame_data/fight_probe_summary.md` após o harness).
4. Paridade gráfica na Trilha R (`R3`–`R5`): diferença máxima `≤ 1 LSB` contra a referência OpenGL `v1.0.2` nas capturas de controle e latência registrada em ms (`p50`/`p99`).
