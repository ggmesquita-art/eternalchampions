# Midknight — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `7`
- **ID do Lutador (`($40,a1)`):** `8`
- **Handler / Tabela Sequencial (6 Botões):** `$05BE3A` → `$05CD82`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05C0B4` → `$05C49E`
- **Precondições (`combat_core.asm`):** No chão (`$10C == 0`), em pé (não agachado, `$101` bit 5 == 0), sem bloqueio (`$10E == 0`) e sem atordoamento.

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **Frente** ≥ 0q → LP (`X`) + MP (`Y`) + HP (`Z`) | 40 | `$05CDA2` | — |
| `0x2D` | Segurar **Baixo (D)** ≥ 5q → Cima (U) → HK (`C`) | 10 | `$05CDB2` | — |
| `0x2E` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 5q | 15 | `$05CDC8` | — |
| `0x2F` | Segurar **LK (`A`) + MK (`B`) + HK (`C`) [segurar]** ≥ 1q | 49 | `$05CDD2` | Maior custo de Inner Strength da tabela (`49`, golpe de dreno de energia/sangue). |
| `0x30` | Segurar **LK (`A`) + HK (`C`) [segurar]** ≥ 10q | 20 | `$05CDDC` | — |
| `0x31` | Segurar **Trás** ≥ 5q → Frente → HP (`Z`) | 20 | `$05CDE6` | — |
| `0x32` | Segurar **Frente** ≥ 0q → LK (`A`) + MK (`B`) + HK (`C`) | 15 | `$05CDFC` | — |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | Cima (U) | 20 | `$05C4BE` |
| `0x2D` | MP (`Y`) | 15 | `$05C4C6` |
| `0x2E` | HK (`C`) | 15 | `$05C4CE` |
| `0x2F` | LK (`A`) | 49 | `$05C4D6` |
| `0x30` | MK (`B`) | 15 | `$05C4DE` |
| `0x31` | HP (`Z`) | 5 | `$05C4E6` |
| `0x32` | LP (`X`) | 10 | `$05C4EE` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |
