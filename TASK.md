# TASK.md — Fila Executável Ativa (Eternal Champions Recomp v3.0)

> **Roadmap estratégico:** [`ROADMAP.md`](ROADMAP.md) · **Progresso histórico (`M0–M10`):** [`docs/PROGRESS.md`](docs/PROGRESS.md) · **Referência FrameGen:** [`docs/FRAMEGEN_ROADMAP.md`](docs/FRAMEGEN_ROADMAP.md).
> **Regra de validação (Windows nativo):** toda alteração em C/C++/CMake exige `.\build.cmd` (`=== BUILD_OK === build\EternalChampionsRecomp.exe`) + `python harness\ec_harness.py --quick --native build\EternalChampionsRecomp.exe` (e suíte `17/17` no fechamento de cada etapa) com `det=0/65536`, `misses=(0,0,0,0)` e `wram_diff=0/65536` (após o harness, rodar `git checkout -- docs/frame_data/fight_probe_summary.md`). Skills obrigatórias para subagentes: [`.agents/skills/ec-build-and-harness`](.agents/skills/ec-build-and-harness/SKILL.md) e [`.agents/skills/ec-disasm-and-hooks`](.agents/skills/ec-disasm-and-hooks/SKILL.md).

---

## 0. Higiene & Fechamento da Linha `v1.x`

- [x] **H0.1 — Consolidação do planejamento (`ROADMAP.md` v3.0 + `TASK.md`)**
  - `task.md` renomeado para `TASK.md` (corrigindo links em `docs/phase-1.md`, `launcher/PLAN.md`, `docs/ROADMAP2.md`); criado [`ROADMAP.md`](ROADMAP.md) na raiz registrando a baseline `v1.0.2` (`71053b3` / `segagenesisrecomp@05d7175`).
  - Corrigidos itens já resolvidos anteriormente que seguiam abertos no backlog antigo: `G0.2` (ambiente 100% Windows + `build.cmd` com vcpkg durável + harness), bug do vitral do Santuário (`sanc_toggle_wall_priority` em `game/ec_boss.c` / [`docs/widescreen.md`](docs/widescreen.md#L71)) e protótipo do Overkill da Arena de Treino (`State 14`, falta só definir o SFX do disparo).
  - Registrada a decisão de **descartar o pseudo-3D estilo 3dSen / `3DPLAN.md`** e **deixar Diorama 2.5D fora de escopo por enquanto**, priorizando **SDL3 + `SDL_gpu`** na Trilha R.
  - *Pendente no working tree (intencionalmente preservado):* ajustes locais em `assets/audio_remaster/voices.toml`, `assets/soundfonts/Orchestra_HQ_Traditional_Realistic_Soundfont.sf2` e alterações antigas de terceiros em `segagenesisrecomp/` (`tools/rb_*.sh`, `tools/rb_statics_resolve.py`, submódulos internos).
- [x] **A5.5 — Validação final do remaster de áudio**
  - *Validado (2026-12-03):* `17/17` BGMs (`bgm_id 0..16`, AC RMS `-43.2..-18.5 dBFS`, stop gaps `-67.2..-180.0 dBFS`, `0.000%` clip, `wram_diff=0/65536`), luta `06` com SFX (`wram_diff=0/65536` em `off`/`dsp`/`hybrid`/`ost`, `0.000%` clip) e `pause` + `--turbo`/`--runtime-uncapped` + `LOAD_STATE` em luta ativa (`pause_tail=-180.0 dBFS`, retoma e pós-load limpos sem notas presas). `remaster_core_selftest.exe`: `27 PASS, 1 FAIL (toml_voices_meta_lida por edição local não commitada do usuário em voices.toml), 1 SKIP`.
- [x] **X1 — Compatibilidade com Lossless Scaling (LSFG)**
  - *Feito (2026-12-03):* botão rápido **"Aplicar ajustes p/ Lossless Scaling (LSFG)"** (`video.fullscreen=1` Sem borda + `video.presentation_rate=0`) + nota de configuração na aba Vídeo ([`launcher/src/screens/settings_screens.cpp`](launcher/src/screens/settings_screens.cpp)) e seção dedicada em [`docs/LAUNCHER.md`](docs/LAUNCHER.md). Validado com `.\build.cmd`, `--selftest-ini`, `--selftest-studio` (`RESULT OK`) e `ec_harness.py --quick` (`det=0/65536`, `misses=(0,0,0,0)`, WS `wram_diff=0/65536`). *(Medição física click-to-photon em PresentMon / câmera 240 fps pendente de execução interativa com o app Lossless Scaling instalado.)*
- [ ] **B1 — Bugfixes abertos prioritários ([`docs/BUG_QUEUE.md`](docs/BUG_QUEUE.md))**
  - [ ] `T4`: investigar e corrigir falha dos sprites nos dois ECs no Round 1 do Trident (`game/ec_boss.c`, `tools/scripts/t4_repro/`).
  - [ ] Definir o SFX de disparo do Overkill da Arena de Treino (`State 14` — *aguarda escolha do usuário*).
  - [ ] Reproduzir e diagnosticar eventual bug no Overkill da Jetta.
  - [ ] Concluir validação interativa do 1º load de save (`T3` staged load) e decidir se exige `GLUE_YIELD_VBLANK` em `glue_prepare_inplace_load`.
- [ ] **L7.QA — QA manual do launcher**
  - Testar 1080p/1440p/4K com controles físicos (Xbox/PlayStation), diálogos nativos, cancelamento/timeout da pré-visualização e toasts de erro de gravação.

---

## 1. Trilha R — Renderização Unificada em SDL3 + `SDL_gpu` (D3D12 / Vulkan / Metal)

> **Objetivo:** substituir o caminho OpenGL 4.3 (`ec_bplus_gl.c`, `ec_hd.c`, `ec_shader_chain.c`, `genesis_hd_gpu.c`) por uma única arquitetura sobre **SDL 3.4+ (`SDL_CreateGPURenderer` + `SDL_GPUDevice`)** + **`SDL_shadercross`**, levando o remaster gráfico completo ao **macOS (Metal)** e liberando **Direct3D 12** e **Vulkan** nativos no Windows e Linux. Substitui `V0`–`V7` de [`docs/FRAMEGEN_ROADMAP.md`](docs/FRAMEGEN_ROADMAP.md).

- [x] **R0.1 — Toolchain, CMake e empacotamento SDL3 + `SDL_shadercross`**
  - *Feito (2026-12-03):* `game/CMakeLists.txt`, `launcher/CMakeLists.txt`, `build.cmd`, `build.sh` e scripts `packaging/{windows,linux}` migrados para SDL `release-3.4.22` (`FetchContent` + cópia de `SDL3.dll` no Windows e RPATH `$ORIGIN` no Linux); PE imports de ambos os `.exe` apontam apenas para `SDL3.dll` (zero `SDL2.dll`; `SDL_shadercross`/compilador de shaders entra junto com `R3.1`).
- [x] **R1.1 — Port SDL2 → SDL3 no runner (`segagenesisrecomp/runner/`)**
  - *Validado (2026-12-03):* migrados `main.c`, `audio.c` (`SDL_AudioStream`), `gamepad.c` (`SDL_Gamepad`), `input_map.c`, `host_window_events.h` / `host_state.h` (`SDL_AtomicInt`, `SDL_PROP_WINDOW_WIN32_HWND_POINTER`), `engine_worker.c`, `replay_writer.c`, `video/genesis_hd_gpu.{h,c}`, `neural/infer/ec_bplus_{gl,ort}.{h,c}`, `game/ec_hd.c` e `game/ec_shader_chain.c`. Harness `17/17` (`det=0/65536`, `misses=(0,0,0,0)`, `gp_ok=True`, WS `16:9` `wram_diff=0/65536`) e smoke test OpenGL sobre SDL3 com Modo B (`mismatches=0`), B+ v3 GL (`fallback=0`, `p50=6.60 ms`), Modo C (`sprite_hd=7/250`) e `.glslp` (`remaster-crisp`, `p50=0.038 ms`) todos verdes.
- [x] **R1.2 — Port SDL2 → SDL3 no launcher (`launcher/src/`)**
  - *Validado (2026-12-03):* migrados `app.cpp`, `render.{h,cpp}` (`SDL_FColor`, `SDL_RenderTexture`, `SDL_RenderReadPixels` -> `SDL_Surface*`), `input.{h,cpp}` (`SDL_Gamepad`, `SDL_StartTextInput(window)`), `studio.{h,cpp}` (`SDL_AudioStream`), `main.cpp`, `font.cpp`, `platform_{win,posix}.cpp`, `theme.cpp`, `preview_job.cpp`, `screens/{saves,about,controls}.cpp`. `--selftest-ini` (`RESULT OK`), `--selftest-studio` (`RESULT OK`) e `--shot --screen video` (exit 0) verdes.
- [x] **R2.1 — `SDL_CreateGPURenderer` + seletor `--video-backend`**
  - *Validado (2026-12-06):* `SDL_GPUDevice` + `SDL_CreateGPURenderer` em `segagenesisrecomp/runner/main.c` (`app_config.{h,c}`, `game_video.h` `present_gpu_requires_opengl`, `launcher/src/schema.cpp`, `game/ec_spec.c` `arg_usage`). Testados `--video-backend d3d12|vulkan|opengl|software` (logs `[VIDEO] gpu_driver=direct3d12|vulkan` e `renderer name=opengl|software`, exit 0) e fallback automático em `SDL_VIDEODRIVER=dummy` (`renderer name=software`, exit 0).
- [x] **R3.1 — Shaders HLSL do B+ Neural & pipeline `SDL_shadercross`**
  - *Validado (2026-12-06):* shaders HLSL (`neural/infer/shaders/bplus_{dedither,conv3x3,upscale}.hlsl`) + equivalentes Metal (`.metal`) compilados em build time via DXC (`game/CMakeLists.txt` + `embed_shader.cmake` -> `bplus_gpu_shaders.h`) para DXIL e SPIR-V (e MSL embarcado para Apple/Metal). `bplus_conv3x3` otimizado com texturas 2D empilhadas, sliding-row `2×2` quad (`[numthreads(16,4,1)]`, `GOK=2`) e FP16 nativo `cs_6_2` (`-enable-16bit-types`), reduzindo D3D12 de `7,67 ms` para `5,58 ms` e Vulkan de `8,60 ms` para `5,73 ms` (`v3_hq` 16:9).
- [x] **R3.2 — Backend B+ Compute em `SDL_gpu` (`neural/infer/ec_bplus_gpu.{h,c}`)**
  - *Validado (2026-12-06):* `SDL_BeginGPUComputePass` com pesos `.bin`, zero-copy via `SDL_PROP_TEXTURE_CREATE_GPU_TEXTURE_POINTER`, `--bplus-backend gpu|auto`, `dedither=off|cbod|both`, `intensity`, medição periódica `measure_frame` para `--bplus-budget-ms` (`budget=0.50 ms` → `frames=10 fallback=30`) e integração em `game/ec_video.c`.
  - *Paridade & Benchmark (RTX 5060 Ti, `--load-slot 6`, 200 quadros):* matriz `16/16` (4 arenas × `4:3`/`16:9`/`off`/`cbod`/`both`/`intensity=0.7`) com `max_abs=1` e `gt1=0` vs GL; `v3_hq` `16:9` (`1592×896`): D3D12 `p50=5,58 ms` (`p99=5,85`), Vulkan `p50=5,73 ms` (`p99=5,95`) vs GL `p50=6,30 ms`; `v3_hq` `fit` (`2048×896`): Vulkan `6,44 ms`, D3D12 `6,92 ms` vs GL `6,71 ms`; `v3_fast`: `4:3` `2,08 ms` D3D12 / `2,29 ms` Vulkan e `16:9` `2,89 ms` D3D12 / `3,08 ms` Vulkan. Launcher `--selftest-ini`/`--selftest-studio` e harness `17/17` (`det=0/65536`, `misses=(0,0,0,0)`, `WS 16:9 wram_diff=0/65536`) verdes.
- [x] **R4.1 — Compositor Modo C em `SDL_gpu` (`game/ec_hd.c`)**
  - *Validado (2026-12-06):* shaders gráficos HLSL/MSL (`game/shaders/hd_{plane,sprite}_{vs,fs}.{hlsl,metal}` + `embed_hd_shaders.cmake` -> `hd_gpu_shaders.h`) e compositor `EcHdSdlGpu` em `game/ec_hd.c` (`SDL_BeginGPURenderPass`, `R16G16B16A16_UINT` lookup map, zero-copy via `SDL_PROP_TEXTURE_GPU_TEXTURE_POINTER` quando B+ está ativo e `tex_raw` `B8G8R8A8_UNORM` quando sem B+); removido `ec_hd_is_active()` de `ec_video_present_gpu_requires_opengl()` em `game/ec_video.c`.
  - *Paridade & Harness:* Modo C puro (`base_tex=NULL`, `planes` e `all`, `sprite_hd=1960/4340`) bit-exact (`max_abs=0`, `gt1=0`, `100.00%`) em D3D12 e Vulkan vs GL; encadeado com B+ `v3_hq` (slots `5, 6, 7, 8` em `16:9` e `4:3`) com `max_abs=1`, `gt1=0`; `ec_harness.py --quick` verde (`det=0/65536`, `misses=(0,0,0,0)`, `WS 16:9 wram_diff=0/65536`).
- [x] **R5.1 — Cadeia de shaders `.slangp` em `SDL_gpu` (`game/ec_shader_chain.c`)**
  - *Validado (2026-12-06):* 5 presets oficiais (`remaster-{crisp,hq,smooth}`, `lite-{scalefx,superxbr}`) migrados para `.slangp` + `assets/shaders/{ec/ec-dedither.slang,libretro-slang/...}`, pré-compilados via `glslang` + `SPIRV-Cross` + `dxc` (`tools/shaders/compile_slang.py` -> `shader_chain_builtins.h` em DXIL/SPIR-V/MSL) e executados em `SDL_gpu` (`ScGpuState` em `game/ec_shader_chain.c`, launcher `schema.cpp`/`shader_params.cpp`/`preview_job.cpp`/`settings_screens.cpp`). Corrigido `remaster-crisp.slangp` (`scale_type0 = source` + `SDL_SCALEMODE_LINEAR`), `ec-dedither.slang` (`gl_FragCoord.xy`) e `ec_shader_chain_needs_opengl()` em `ec_video.c`/`ec_spec.c`.
  - *Paridade & Harness:* D3D12 (DXIL) vs Vulkan (SPIR-V) em slot 6 `16:9` nos 5 presets + `remaster-hq + Modo C` com `mean_abs <= 0.108` (`remaster-crisp` `0.053` `p99=2`, `lite-scalefx` `0.000` `p99=0`, `lite-superxbr` `0.000` `p99=0`, `remaster-hq` `0.108`, `remaster-smooth` `0.053`, `remaster-hq+Modo C` `0.043`); `ec_harness.py --quick` verde (`det=0/65536`, `misses=(0,0,0,0)`, `WS 16:9 wram_diff=0/65536`).
- [x] **R6.1 — Validação multi-backend, empacotamento `v2.0` e limpeza GL**
  - *Validado (2026-12-06):* matriz Windows `28/28 PASS` (`{D3D12, Vulkan}` × `{nativo 4:3, 16:9, 21:9, B+ v3_hq/v3_fast, Modo C planes/all, 5 presets .slangp, combo}` + `software` + `SDL_VIDEODRIVER=dummy`); shaders MSL embarcados verificados em `build/generated/{bplus_gpu_shaders,hd_gpu_shaders,shader_chain_builtins}.h` *(execução runtime Metal em Apple Silicon pendente de host macOS físico)*.
  - *Limpeza GL & Docs:* removidos `neural/infer/ec_bplus_gl.{h,c}`, caminhos OpenGL 4.3 de `game/ec_hd.c` (`-746` linhas), `game/ec_shader_chain.c` (`-812` linhas), `game/ec_video.c`/`ec_spec.c` (`gl` mantido como alias depreciado p/ `gpu`), presets `.glslp`/`.glsl` e `assets/shaders/libretro/`; atualizados `launcher/src/*`, `tools/pipeline/check_shader_presets.py` (`OK`), `README.md`, `docs/CONFIGURATION_AND_CLI.md` e `docs/LAUNCHER.md`.
  - *Gates pós-limpeza:* `.\build.cmd` OK, smoke tests pós-GL (`d3d12_combo`, `vulkan_combo`, `software_fb`, `dummy_auto`, `gl_alias_bplus`, `glslp_legacy_warn`) `6/6 PASS`, `--selftest-ini` e `--selftest-studio` `RESULT OK`, e harness completo `17/17 PASS` (`det=0/65536`, `misses=(0,0,0,0)`, `interp_diff=0/65536`, `WS 16:9 wram_diff=0/65536`, com isolamento `GENESIS_NO_SETTINGS=1` / `GENESIS_NO_LIVE_INPUT=1` em `runner/main.c` + `ec_harness.py` contra drift de gamepad/settings locais).

---

## 2. Trilhas X2 & I — Fluidez 120/144 Hz ([`docs/FRAMEGEN_ROADMAP.md`](docs/FRAMEGEN_ROADMAP.md))

- [x] **X2 — NVIDIA Smooth Motion** — confirmar engate sobre apresentação D3D12/Vulkan do `SDL_gpu`, medir latência e comportamento em flicker 30 Hz, documentar no launcher.
  - *Fechado (base de código/launcher/docs; check interativo de HW pendente):* botão predefinido "Aplicar ajustes p/ NVIDIA Smooth Motion" e documentação em `docs/LAUNCHER.md` + `docs/CONFIGURATION_AND_CLI.md` prontos sobre `SDL_gpu` D3D12/Vulkan (`--selftest-ini` e `--selftest-studio` `RESULT OK`). Ativação do toggle físico no NVIDIA App e medição com PresentMon / flicker 30 Hz em tela ficam pendentes de verificação interativa em hardware.
- [x] **I0 — Liberar alta taxa (`presentation_rate > 0`) com `present_gpu` ativo** — remover restrição `frame_texture == texture` (`runner/main.c`) e validar orçamento por quadro.
  - *Fechado:* `use_present_gpu` liberado no loop de alta taxa em `segagenesisrecomp/runner/main.c`; validado em 144 Hz sobre D3D12 (`lite-scalefx` 8 passes, `84/84` quadros) e Vulkan (`remaster-crisp`, `85/85` quadros).
- [x] **I1 — Captura VDP *double-buffered* por tick (`≤ 0,1 ms`)** — `presentation_capture`, `presentation_reset`, `presentation_state_save/load`.
  - *Fechado:* `game/ec_interp.{h,c}` integrado ao `GameVideo` (`0,0133–0,0224 ms/tick` médio nos testes `4:3`, `16:9` e shaders, bem abaixo de `0,1 ms`; `16 bytes` no anel de rewind; bypass com custo zero em `presentation_rate=0`).
- [x] **I2 — Interpolação modular de câmera, planos e *line-scroll*** — detecção de descontinuidade + suporte a `widescreen` / `floor_coverage.toml`.
  - *Fechado:* interpolação modular de H/V/line-scroll + `x0` widescreen (`ec_interp.c`), corte em transições (`hits=0 cuts=73` no boot/título) e supressão em camera shake oscilatório (`slot 5`, `slot 6`, `slot 7`, `slot 8`).
- [x] **I3 — Rastreamento e interpolação de metasprites na SAT** — manter arte por `phase < 0,5`, ignorar alfa de flicker 30 Hz e validar em 20 lutas.
  - *Fechado:* rastreamento SAT/widescreen (`objid` + vizinho mais próximo), corte de arte em `phase < 0,5`, posicionamento exato sem ghosting alfa em sprites sem par/30 Hz, hashes distintos por subquadro (`21/58` ticks ativos em `walk.ecm`) e suíte `17/17 PASS` (`det=0/65536`, `misses=(0,0,0,0)`, `interp_diff=0/65536`, `WS 16:9 wram_diff=0/65536`).
- [x] **I3.5 — FrameGen Optical Flow em `SDL_gpu` (Opção B1)** — pipeline compute de fluxo óptico direto na GPU em D3D12 e Vulkan.
  - *Fechado:* `game/ec_framegen.{h,c}` + shaders `game/shaders/fg_{luma_down,flow_search,flow_smooth,warp}.{hlsl,metal}` integrados via `ec_video.c` e `ec_spec.c` (`--framegen flow|vdp`, `EC_FRAMEGEN`, `[ec.video] framegen`), toggle no launcher (`schema.cpp`, `settings_screens.cpp`), compilação via `.\build.cmd`, validação D3D12/Vulkan + B+ (`512×224`, `generated > 0`, `fallback=0`), `--selftest-ini` e `ec_harness.py --quick` verdes.
- [x] **I5 — Exposição no launcher e docs** — opção "Suavização de movimento" com aviso de +1 tick e desligamento em netplay/turbo.
  - *Fechado:* `launcher/src/schema.cpp`, `launcher/src/screens/settings_screens.cpp`, `docs/LAUNCHER.md` e `docs/CONFIGURATION_AND_CLI.md` atualizados com aviso de `+1 tick (~16,6 ms)` e desligamento automático em netplay/turbo.
- [ ] **I4 / X4 / X3 *(condicional / futuro)*** — vetores de movimento + profundidade sintética (`RG16F`), FSR 3.1 FG / DLSS-G e Optiscaler caso haja acesso limpo aos handles nativos DX12/Vulkan.

---

## 3. Trilha F — Polimento & Backlog de Baixa Prioridade

- [x] **F3 — PAUSE → Sair para o Menu:** mini-menu visual seguro (`RESUME / EXIT TO MENU`) no `Main_PauseLoop` via hook nativo sem patch na ROM.
  - *Fechado:* `game/ec_pause.{h,c}` integrado em `game/game.toml` (`$002718`, `$002750`, `$00276E`, `$002596`, `$002306`), `ec_spec.c`, `ec_video.c` (`overlay_scanline` para 4:3 e widescreen) e `ec_interp.c`; validado em `slot 6` 16:9 e 4:3 (`EXIT TO MENU` -> Estado `0x0001` Main Menu, `RESUME` -> Estado `0x0019` com `$FD68=FFFF`, telas conferidas).
- [x] **F4.1 — Auditoria State 14 (1P original) & stall DMA `3402866`:** validar fluxo Holo-Trainer sem `--unlock-boss` e revisar necessidade do stall DMA.
  - *Fechado:* todos os hooks de `ec_boss.c` no Estado 14 verificados estritamente atrás de `s_unlock_boss != 0` (`12_holo_trainer_s14.ecm` PASS + saída via pause `F3` -> Estado `1` limpa em `unlock=0`); stall DMA em `segagenesisrecomp/runner/video/genesis_vdp.c` revertido para taxa dependente de raster (`205u`/`166u` blank, `18u`/`16u` ativo) e auditado na suíte `17/17 PASS` (`det=0/65536`, `interp_diff=0/65536`, `misses=(0,0,0,0)`). Ver [`docs/BUG_QUEUE.md`](docs/BUG_QUEUE.md) §5.
- [x] **F4.2 — Movelists completas:** extração e consolidação em `docs/movements/`.
  - *Fechado:* 10 movelists completas extraídas da ROM US (`loc_05C632` 6 botões + `loc_05C204` 1 botão + Taunt `0x35` + precondições `Sub_05BC60..Sub_05BE9E` + 5 formas do EC) em [`docs/movements/`](docs/movements/README.md), com mapeamento de botões confirmado em `Menu_ButtonConfig` (`$02644C`) e probe dinâmico em WRAM (`Shadow ID=0x2D` `IS: 52->2`).
- [ ] **F4.3 — Opcionais / Adiados:**
  - [ ] `G3.3` *(opcional)*: atualizar `enforce_silhouette()` em `tools/pipeline/comfy_upscale.py` para máscara alfa suave em sprites Modo C.
  - [ ] `G4.3` *(adiado)*: Modo B (`genesis_hd_gpu`) compatível com `--widescreen`.
  - [ ] `M8` *(adiado)*: expansão Sega CD (*Challenge from the Dark Side*).

---

## 4. Trilha H — Nomes dos Personagens Abaixo da Barra de Energia

> **Objetivo:** exibir os nomes de P1 e P2 abaixo das barras de vida (`x = 30..137` e `x = 185..292`, `y = 13..20` em coordenadas nativas) como overlay *host-only* opt-in (`det=0/65536`, `wram_diff=0/65536`, `png_eq=True` por padrão).

- [x] **H1 — Auditoria de geometria HUD, marcadores de vitória e visibilidade em combate**
  - Verificar em luta multi-round (Round 1/2, Best-of-3), transições, *fade-to-black*, pause, overkills e vitória onde ficam os marcadores de vitória (`$9350`/`$934E`), Yin-Yang e barras (`$DF7A`, `$D858`), fechando o predicado exato `ec_hud_names_should_draw()` e as coordenadas finais `(x, y)` sem colisão em `320×224` e widescreen.
  - Confirmar leitura segura de P1/P2 (`$9CBE`/`$9CBC` vs `$AB86+$6C`/`$AA52+$6C`, incluindo Demo/Attract, 1P, 2P VS, Holo-Trainer `State 14`, Santuário `State 18` e espelho) e adicionar getter *read-only* `ec_boss_get_form(int slot)` em [`game/ec_boss.h`](game/ec_boss.h) / [`game/ec_boss.c`](game/ec_boss.c).
  - *Fechado:* auditoria empírica nos filmes `16_2p_vs_match_end_s24_to_s1` (multi-round `MATCH 2 / 1 TO 0` e vitória), `17_2p_vs_overkill_trident_s24` (overkill `$9C7C=1`), `12_holo_trainer_s14` (State 14 com placar `00050` centralizado sob o timer e bolinha verde/vermelha em `x≈300`) e `13_boss_sanctuary_s18` (State 18). Confirmado que `$9CBE`/`$9CBC` (`0..9`) + `$AB86+$40`/`$AA52+$40` (`obj_id` via `dat_C124`; `+$6C` é `0x0182/0x0183`, não `char_id`), que zero elementos colidem com `y = 22..31` sob `x = 30..137` / `x = 185..292`, e que `$DF7A` permanece `17` em overkill enquanto os sprites de barra no shadow SAT (`$DF7E`) caem para `0/0` — definindo `ec_hud_names_should_draw()` por estado de arena + `reg[1]&0x40` + CRAM não-preta + barras P1/P2 presentes em `$DF7E`. Adicionado `ec_boss_get_form(int slot)` em [`game/ec_boss.h`](game/ec_boss.h) / [`game/ec_boss.c`](game/ec_boss.c).
- [x] **H2 — Módulo `game/ec_hud_names.{h,c}` e rasterizador de fonte pixel 5×7 com contorno**
  - Criar `game/ec_hud_names.h` e `game/ec_hud_names.c` (100% *read-only* em WRAM/VDP) com tabela dos 10 personagens + nome/sufixo das 5 formas do Eternal Champion, fonte 5×7 completa (`A–Z`, `0–9`, `-`, `:`, espaço), contorno preto 1 px + gradiente vertical claro/dourado de alto contraste, alinhamento P1 à esquerda (`left + 30`) e P2 à direita (`left + 292 - w`) com *clipping* seguro a `[0, width)`.
  - Registrar `ec_hud_names.c` em [`game/CMakeLists.txt`](game/CMakeLists.txt) e validar build limpo (`.\build.cmd`).
  - *Fechado:* [`game/ec_hud_names.h`](game/ec_hud_names.h), [`game/ec_hud_names.c`](game/ec_hud_names.c) e [`game/CMakeLists.txt`](game/CMakeLists.txt) implementados com fonte 5×7 caixa alta completa, gradiente dourado vertical, contorno preto 8-vizinhos e helper unificado `hud_names_apply_line()`.
- [x] **H3 — Integração no pipeline de vídeo (4:3, Widescreen, `ec_interp`, B+, Modo C, FrameGen)**
  - Chamar `ec_hud_names_draw_line(vdp, out, width, line)` em `ec_video_overlay_scanline()` ([`game/ec_video.c`](game/ec_video.c), antes do overlay de pause para que o menu de pause fique acima) e ao final do loop de linhas em `ec_interp_render()` ([`game/ec_interp.c`](game/ec_interp.c)) para evitar piscar em `--framegen vdp`.
  - Garantir compatibilidade com `y < 36` no `fg_warp` (`--framegen flow`) e validar visualmente a legibilidade sob nativo, B+ `v3_hq`, Modo C e presets `.slangp`.
  - *Fechado:* integrado em [`game/ec_video.c`](game/ec_video.c), [`game/ec_interp.c`](game/ec_interp.c) e [`game/ec_hd.c`](game/ec_hd.c) (`ec_hud_names_mask_hd_row` limpa `layer`/`spr_owner` em `s_pixel_map` na faixa `y=22..30` para que planos/sprites HD do Modo C não cubram os nomes).
- [x] **H4 — Configuração opt-in (`CLI` / `ENV` / `settings.ini` / Launcher / Docs)**
  - Adicionar `ec_hud_names_set_enabled()` / `ec_hud_names_is_enabled()` (default `0`), flag CLI `--hud-names` / `--no-hud-names`, variável `EC_HUD_NAMES`, chave `[ec.video] hud_names = 0|1` em [`game/ec_spec.c`](game/ec_spec.c) (com precedência CLI > ENV > INI e `--no-settings` mantendo `0`).
  - Expor toggle "Nomes dos lutadores no HUD" em [`launcher/src/schema.cpp`](launcher/src/schema.cpp) e [`launcher/src/screens/settings_screens.cpp`](launcher/src/screens/settings_screens.cpp); atualizar [`docs/CONFIGURATION_AND_CLI.md`](docs/CONFIGURATION_AND_CLI.md) e [`docs/LAUNCHER.md`](docs/LAUNCHER.md).
  - *Fechado:* flags `--hud-names`/`--no-hud-names`, `EC_HUD_NAMES` e `[ec.video] hud_names = 0|1` em [`game/ec_spec.c`](game/ec_spec.c), toggle no launcher em [`launcher/src/schema.cpp`](launcher/src/schema.cpp) / [`launcher/src/screens/settings_screens.cpp`](launcher/src/screens/settings_screens.cpp) e docs atualizados em [`docs/CONFIGURATION_AND_CLI.md`](docs/CONFIGURATION_AND_CLI.md) / [`docs/LAUNCHER.md`](docs/LAUNCHER.md).
- [x] **H5 — Matriz de validação visual, determinismo e regressão**
  - Capturar e inspecionar screenshots em `4:3`, `16:9` e `21:9` cobrindo: todos os 10 lutadores (incluindo nomes longos como `MIDKNIGHT` e `ETERNAL CHAMPION` + formas `DRAGON`/`FALCON`/`SHARK`/`TIGER`), espelho, multi-round com marcador de vitória, Holo-Trainer (`State 14`), Santuário (`State 18`), B+ `v3_hq` + Modo C + `.slangp` + FrameGen (`flow` e `vdp`) e Pause ativo.
  - Executar portões obrigatórios: `.\build.cmd`, `EternalChampions.exe --selftest-ini <tmp>`, `python harness\ec_harness.py --native build\EternalChampionsRecomp.exe` (`17/17 PASS`, `det=0/65536`, `misses=(0,0,0,0)`, `png_eq=True`, `wram_diff=0/65536`, restaurando `git checkout -- docs/frame_data/fight_probe_summary.md`) e `graphify update .`.
  - *Fechado:* `.\build.cmd` (`=== BUILD_OK ===`), capturas visuais inspecionadas em `4:3` (`m16` multi-round/vitória, `m17` overkill com ocultação limpa, `m12` Holo-Trainer State 14, `m13` Santuário State 18), `16:9` (`--framegen flow|vdp`, Pause, Modo C `planes` + B+ `v3_hq` + `remaster-crisp`, forma `CHAMPION: DRAGON` via `--unlock-boss`) e `21:9`, launcher `--selftest-ini` (`RESULT OK`) + `--shot --screen video`, e suíte completa `17/17 PASS` + `16/16` WS `16:9` no `ec_harness.py` (`det=0/65536`, `png_eq=True`, `misses=(0,0,0,0)`, `interp_diff=0/65536`, `wram_diff=0/65536`).

---

## 5. Trilha P (`v2.0.1`) — Otimização Optical Flow & Compatibilidade Linux/macOS/CLI

> **Contexto:** após validação de usuário do release `v2.0.0` em **macOS (Apple M5, Metal)** (`B+ v3_hq + Modo C` funcionando com `fallback=0`, porém `--framegen flow` lento a `1,26` presents/tick) e **Linux** (drivers Vulkan estritos sem `shaderFloat16` + ausência de fallback `flow → vdp` em OpenGL + aliases ignorados em CLI e `--help` desatualizado).

- [x] **P1 — Otimização do Optical Flow GPU (`ec_framegen.c`, `fg_luma_down`, `fg_flow_search`, `fg_warp`)**
  - Reduzir pirâmide para `FG_LEVELS = 3` com `L0 <= 256` px (`down_scale` dinâmico + `box_luma_rgba8` até `16×` em `4×4` taps).
  - Cachear patch `3×3` de `u_src` em registradores uma vez por thread e remover `sample_dst_bilerp` do `fg_flow_search.{hlsl,metal}` usando busca em grade inteira (`radius=1` no `L0`, `3` no nível topo, `2` no meio) + refinamento parabólico inteiro.
  - Migrar `fg_warp.{hlsl,metal}` e `ec_framegen.c` para amostragem bilinear em hardware (`SDL_GPUSampler` + `SDL_BindGPUComputeSamplers`).
  - *Fechado:* implementado em [`game/ec_framegen.c`](game/ec_framegen.c) e `game/shaders/fg_{luma_down,flow_search,warp}.{hlsl,metal}` (`FG_LEVELS=3`, `L0=199x112` em 16:9 `1592x896`, `radius` 3/2/1, `SDL_BindGPUComputeSamplers` + `SampleLevel`/`sample`), validado em D3D12 (`presents=238 generated=233`) e Vulkan (`presents=238 generated=234` no slot 5 e `presents=118 generated=115` no slot 7) com capturas inspecionadas limpas.
- [x] **P2 — Remoção de `Float16` / `cs_6_2` no B+ Neural (`bplus_conv3x3.hlsl`, `game/CMakeLists.txt`)**
  - Trocar `half4` por `float4` em `neural/infer/shaders/bplus_conv3x3.hlsl` e compilar com `cs_6_0` em `game/CMakeLists.txt` para eliminar `OpCapability Float16` do SPIR-V no Linux/Vulkan (preservando `bplus_conv3x3.metal` inalterado para macOS).
  - *Fechado:* [`neural/infer/shaders/bplus_conv3x3.hlsl`](neural/infer/shaders/bplus_conv3x3.hlsl) e [`game/CMakeLists.txt`](game/CMakeLists.txt) atualizados (`cs_6_0`), SPIR-V validado em runtime sob Vulkan `EC_GPU_DEBUG=1` com `B+ v3_hq` (`fallback=0`, `output=1592x896`) e zero erros de validação.
- [x] **P3 — Fallback automático `flow → vdp` & Aliases CLI/ENV (`ec_framegen.{h,c}`, `ec_video.c`, `ec_spec.c`)**
  - Notificar `ec_framegen_notify_no_gpu()` em `ec_video_present_gpu()` quando `SDL_GetGPURendererDevice(renderer) == NULL` (`opengl`/`software`), destravando `ec_interp_render()`.
  - Unificar `ec_resolve_bplus_model_alias()` e `ec_resolve_hd_manifest_alias()` em `game/ec_spec.c` aplicando em CLI (`--bplus-model`, `--hd-manifest`), ENV (`EC_BPLUS_MODEL`, `EC_HD_MANIFEST`) e `settings.ini`.
  - *Fechado:* validado em `--video-backend opengl --presentation-rate 120 --framegen flow` (`[FRAMEGEN] Optical Flow requires SDL_gpu backend ... falling back to VDP interpolation` e `[EC_INTERP] calls=180 hits=176 cuts=4`, `interpolated=176`), e aliases `v3_hq`/`animesharp` confirmados via CLI e `EC_BPLUS_MODEL`/`EC_HD_MANIFEST`.
- [x] **P4 — Sincronia do `--help` (`segagenesisrecomp/runner/main.c`, `game/ec_spec.c`)**
  - Atualizar `print_runner_usage()` (`--rom`, `--presentation-rate`, `--no-settings`, `--no-live-input`, `--interlace-display <tv|raw>`, `--pacing <fiber|accurate>`) e esclarecer aliases em `g_game_spec.arg_usage`.
  - *Fechado:* `.\build\EternalChampionsRecomp.exe --help` conferido com todas as flags atualizadas e descrições dos aliases de modelo/manifesto.
- [x] **P5 — Validação multi-backend, visual e determinismo**
  - `.\build.cmd` limpo (DXIL + SPIR-V `cs_6_0`), testes D3D12 + Vulkan (`EC_GPU_DEBUG=1` + captura Optical Flow), teste OpenGL `120 Hz` fallback `flow → vdp`, aliases CLI (`--bplus-model v3_hq`), `--help`, `--selftest-ini`, `ec_harness.py` (`det=0/65536`, `png_eq=True`, `misses=(0,0,0,0)`, `wram_diff=0/65536`) e `graphify update .`.
  - *Fechado:* `.\build.cmd` (`=== BUILD_OK ===`), D3D12 (`generated=233`), Vulkan (`generated=234`/`115`), OpenGL fallback (`interpolated=176`), `--selftest-ini` (`RESULT OK`), `ec_harness.py --quick` (`det=0/65536`, `png_eq=True`, `misses=(0,0,0,0)`, `WS 16:9 wram_diff=0/65536`), `graphify update .` concluídos.

---

## 6. Arquivo Histórico — Marcos Concluídos (`M0–M10`, `v1.0.0–v1.0.2`)

- [x] **M0–M1:** setup, `vasm` 1.9d, Ghidra/REA, disassembly byte-a-byte (`373.204 B`), `ram_map.toml`, arbitragem 4-vias (`BlastEm`/`GPGX`/`ares`/`Native`), mapeamento VDP Reg 11 H-Scroll.
- [x] **M2–M3:** recompilação estática 100% nativa (`EternalChampionsRecomp`), suíte `17/17` `.ecm` (`det=0/65536`, `png_eq=True`, `misses=(0,0,0,0)`), correção do fim de partida e Duff's device `$05E242`.
- [x] **M4–M6 / GW:** renderer `GameVideo`, Widescreen `16:9` (`398×224`) / `21:9` (`512×224`) / `32:9` / `fit` (`wram_diff=0/65536`), snapshot na linha 0, hooks passivos `$E684`/`$E6CE`/`$E7B0` para pilares/decorações descartadas e parallax nas bordas ([`docs/widescreen.md`](docs/widescreen.md)).
- [x] **G0–G4.2 (Trilha G):** ambiente Windows nativo (`build.cmd`, `ec_harness.py`), Laboratório de Teachers, dataset `1397` frames `v3`, B+ `v3_fast` (`ch40/nb3`: `1,87 ms` 4:3 / `2,92 ms` fit em GL RTX 5060 Ti), `v3_hq` (`ch56/nb4`: `4,03 ms` / `6,31 ms`) e `v3_hq_janai` com register tiling `PXW=8` + paridade `≤ 1 LSB` (`15/15`), ORT API negociação e fallback CUDA, `--hd-mode off|planes|all` e 27 planos AnimeSharp em `assets/hd/planes_v3/` ([`docs/modo_c_planos.md`](docs/modo_c_planos.md)).
- [x] **S1–S3 (Trilha S):** `game/ec_shader_chain.{h,c}` (parser `.glslp` + FBO ping-pong + `GL_TIME_ELAPSED`), 5 presets curados sem CRT em `assets/shaders/presets/`, CLI `--shader-preset`/`--shader-param` e `settings.ini` (`S3.2` hotkey cancelado por conflito com F1–F9).
- [x] **A1–A5.4 (Trilha A):** arquitetura Z80 documentada, bug de Blade corrigido, 17 MIDIs extraídos limpos, catálogo global de 52 vozes FM (`voices.toml`, hash FNV-1a), motor `game/ec_audio.{h,c}` + `tsf.h` com `audio_mixer_set_audition` e DSP custo-zero, `tools/audio/mixer_studio.py` e `tsf_midi_synth.dll`.
- [x] **L0–L7 (Launcher & Packaging `v1.0.0–v1.0.2`):** frontend `EternalChampions` (`schema.cpp`, `ini.cpp`, telas, controles P1–P6, arte extraída da ROM, pré-visualização, Estúdio de Remaster integrado), correção dos 14 achados da revisão L7, builds/instaladores Windows (Inno Setup), Linux (`.deb`/`.tar.gz`) e macOS Apple Silicon (`.app` com SDL2/SDL3/libpng embutidos).
- [x] **M10 & F1–F2:** Xbox 6-button, `--unlock-boss` + troca de forma do EC, Overkills do Santuário (vitral corrigido) e Holo-Trainer (falta só som), Energy Drain Midknight, Savegame V2 portátil (`ECRB2sav`), Hotkey `F12`, `--help` e [`docs/CONFIGURATION_AND_CLI.md`](docs/CONFIGURATION_AND_CLI.md).
