# Jetta Maxx — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `3`
- **ID do Lutador (`($40,a1)`):** `11`
- **Handler / Tabela Sequencial (6 Botões):** `$05BD8E` → `$05CC3A`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05C158` → `$05C5B2`
- **Precondições (`combat_core.asm`):** Regras especiais em `Sub_05BD8E`: agachada (`$101` b5) aceita só `0x2E`/`0x32`; em pé no chão bloqueia `0x32` (aéreo/agachada) e aceita `0x31` só em chain saindo de `0x30`.

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **Trás** ≥ 10q → Frente → HP (`Z`) | 20 | `$05CC5E` | — |
| `0x2D` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 10q | 15 | `$05CC74` | — |
| `0x2E` | Segurar **Baixo (D)** ≥ 10q → Cima (U) → LK (`A`) + HK (`C`) [borda] | 25 | `$05CC7E` | Permitido agachada (`$101` bit 5) e em pé no chão. |
| `0x2F` | Segurar **Trás** ≥ 10q → Frente → LP (`X`) + MP (`Y`) [borda] | 10 | `$05CC94` | — |
| `0x30` | Segurar **Baixo (D)** ≥ 10q → Cima (U) → MP (`Y`) | 30 | `$05CCAA` | Habilita transição para `ID 0x31` quando `$A8 == 0x30`. |
| `0x32` | Segurar **LK (`A`) + HK (`C`) [segurar]** ≥ 5q | 15 | `$05CCC0` | Restrito a estado aéreo (`$10C != 0`) ou agachada (`$101` bit 5); bloqueado em pé no chão. Nota: `ID 0x31` aparece no guard de `Sub_05BD8E` como follow-up interno de `0x30`, sem entrada direta na tabela `$05CC3A` (🔒/chain). |
| `0x33` | Segurar **LK (`A`) + MK (`B`) [segurar]** ≥ 2q | 15 | `$05CCCA` | — |
| `0x34` | Segurar **MK (`B`) + HK (`C`) [segurar]** ≥ 2q | 15 | `$05CCD4` | — |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | HP (`Z`) | 20 | `$05C5D6` |
| `0x2D` | MK (`B`) | 15 | `$05C5DE` |
| `0x2E` | HK (`C`) | 25 | `$05C5E6` |
| `0x2F` | MP (`Y`) | 10 | `$05C5EE` |
| `0x30` | LP (`X`) | 30 | `$05C5F6` |
| `0x32` | Cima (U) | 15 | `$05C5FE` |
| `0x33` | LP (`X`) + MP (`Y`) | 15 | `$05C606` |
| `0x34` | MP (`Y`) + HP (`Z`) | 15 | `$05C60E` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |
