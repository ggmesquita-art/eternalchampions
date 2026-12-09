# Jonathan Blade — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `2`
- **ID do Lutador (`($40,a1)`):** `10`
- **Handler / Tabela Sequencial (6 Botões):** `$05BE02` → `$05CCDE`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05C122` → `$05C54E`
- **Precondições (`combat_core.asm`):** No chão (`$10C == 0`), em pé (não agachado, `$101` bit 5 == 0), sem bloqueio (`$10E == 0`) e sem atordoamento.

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **Trás** ≥ 6q → Frente → HP (`Z`) | 25 | `$05CD02` | — |
| `0x2D` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 3q | 30 | `$05CD18` | — |
| `0x2E` | Segurar **Trás** ≥ 6q → Frente → LP (`X`) + MP (`Y`) | 10 | `$05CD22` | — |
| `0x2F` | Segurar **LK (`A`) + MK (`B`) [segurar]** ≥ 1q | 12 | `$05CD38` | — |
| `0x30` | Segurar **LK (`A`) + MK (`B`) + HK (`C`) [segurar]** ≥ 3q | 20 | `$05CD42` | — |
| `0x31` | Segurar **LK (`A`) + HK (`C`) [segurar]** ≥ 6q | 20 | `$05CD4C` | — |
| `0x32` | Segurar **Trás** ≥ 3q → Frente → HK (`C`) | 12 | `$05CD56` | — |
| `0x33` | Segurar **Trás** ≥ 6q → Frente → MP (`Y`) + HP (`Z`) | 10 | `$05CD6C` | — |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | MP (`Y`) | 25 | `$05C572` |
| `0x2D` | HK (`C`) | 30 | `$05C57A` |
| `0x2E` | Baixo (D) | 10 | `$05C582` |
| `0x2F` | LK (`A`) | 12 | `$05C58A` |
| `0x30` | HP (`Z`) | 20 | `$05C592` |
| `0x31` | MK (`B`) | 20 | `$05C59A` |
| `0x32` | Cima (U) | 12 | `$05C5A2` |
| `0x33` | LP (`X`) | 10 | `$05C5AA` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |
