# Eternal Champion — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `9`
- **ID do Lutador (`($40,a1)`):** `12`
- **Handler / Tabela Sequencial (6 Botões):** `$05BE72` → `$05CE0C`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05C1CE` → `$05C616`
- **Precondições (`combat_core.asm`):** No chão (`$10C == 0`), em pé (não agachado, `$101` bit 5 == 0), sem bloqueio (`$10E == 0`) e sem atordoamento. Jogável com `--unlock-boss`.

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 5q | 0 | `$05CE18` | Custo `0` (disparo/ataque especial de socos). |
| `0x2D` | Segurar **LK (`A`) + MK (`B`) + HK (`C`) [segurar]** ≥ 5q | 0 | `$05CE22` | Custo `0` (teleporte/ataque especial de chutes). |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | HK (`C`) | 0 | `$05C622` |
| `0x2D` | MK (`B`) | 0 | `$05C62A` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |

## Formas Alternativas (`--unlock-boss`, `game/ec_boss.c`)

| Forma | Índice | Atalho (`--unlock-boss`) | Blob ROM (`k_form_blob`) | IA ROM (`k_form_ai`) |
|---|---|---|---|---|
| Base | `0` | Padrão inicial | `$05E8A4` | `$041C06` |
| Dragão (*Dragon*) | `1` | `MODE + Y` | `$05EFC4` | `$0428E6` |
| Fênix (*Falcon*) | `2` | `MODE + A` | `$05F57A` | `$042F42` |
| Tubarão (*Shark*) | `3` | `MODE + X` | `$05FB7C` | `$043556` |
| Tigre (*Tiger*) | `4` | `MODE + B` | `$060066` | `$043866` |
