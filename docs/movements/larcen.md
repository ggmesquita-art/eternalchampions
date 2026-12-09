# Larcen Tyler — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `8`
- **ID do Lutador (`($40,a1)`):** `4`
- **Handler / Tabela Sequencial (6 Botões):** `$05BC60` → `$05C8D2`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05C006` → `$05C332`
- **Precondições (`combat_core.asm`):** Somente no chão (`$10C == 0`) e sem atordoamento (`$E7` bit 3 == 0).

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **Trás** ≥ 1q → LP (`X`) [segurar] | 10 | `$05C8F6` | — |
| `0x2D` | Segurar **Trás** ≥ 1q → Frente → HP (`Z`) | 15 | `$05C906` | — |
| `0x2E` | Segurar **Baixo (D)** ≥ 5q → Cima (U) → HK (`C`) | 10 | `$05C91C` | — |
| `0x32` | Segurar **Cima (U)** ≥ 0q → LK (`A`) | 0 | `$05C932` | Custo `0` de Inner Strength (`Up + LK(A)`). |
| `0x2F` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 1q | 20 | `$05C944` | — |
| `0x30` | Segurar **LK (`A`) + MK (`B`) + HK (`C`) [segurar]** ≥ 1q | 25 | `$05C94E` | — |
| `0x33` | Segurar **Trás** ≥ 1q → Frente → MP (`Y`) | 10 | `$05C958` | — |
| `0x34` | Segurar **LK (`A`) + HK (`C`) [segurar]** ≥ 2q | 15 | `$05C96E` | — |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | MK (`B`) | 10 | `$05C356` |
| `0x2D` | LP (`X`) | 15 | `$05C35E` |
| `0x2E` | Cima (U) | 10 | `$05C366` |
| `0x32` | LP (`X`) + MP (`Y`) | 0 | `$05C36E` |
| `0x2F` | HP (`Z`) | 20 | `$05C376` |
| `0x30` | HK (`C`) | 25 | `$05C37E` |
| `0x33` | MP (`Y`) | 10 | `$05C386` |
| `0x34` | LK (`A`) | 15 | `$05C38E` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |
