# Xavier Pendragon — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `6`
- **ID do Lutador (`($40,a1)`):** `9`
- **Handler / Tabela Sequencial (6 Botões):** `$05BD56` → `$05CBB0`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05C0EC` → `$05C4F6`
- **Precondições (`combat_core.asm`):** No chão (`$10C == 0`), em pé (não agachado, `$101` bit 5 == 0), sem bloqueio (`$10E == 0`) e sem atordoamento.

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **Trás** ≥ 10q → Frente → HP (`Z`) | 25 | `$05CBD0` | — |
| `0x2D` | Segurar **Trás** ≥ 10q → Frente → LP (`X`) | 15 | `$05CBE6` | — |
| `0x2E` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 2q | 25 | `$05CBFC` | — |
| `0x2F` | Segurar **Trás** ≥ 2q → Frente → MP (`Y`) | 20 | `$05CC06` | — |
| `0x30` | Segurar **LK (`A`) + MK (`B`) + HK (`C`) [segurar]** ≥ 2q | 15 | `$05CC1C` | — |
| `0x31` | Segurar **LP (`X`) + MP (`Y`) [segurar]** ≥ 2q | 10 | `$05CC26` | — |
| `0x32` | Segurar **LK (`A`) + HK (`C`) [segurar]** ≥ 2q | 20 | `$05CC30` | — |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | MP (`Y`) | 25 | `$05C516` |
| `0x2D` | MK (`B`) | 15 | `$05C51E` |
| `0x2E` | Cima (U) | 25 | `$05C526` |
| `0x2F` | LP (`X`) | 20 | `$05C52E` |
| `0x30` | HK (`C`) | 15 | `$05C536` |
| `0x31` | LK (`A`) | 10 | `$05C53E` |
| `0x32` | HP (`Z`) | 20 | `$05C546` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |
