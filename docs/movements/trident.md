# Trident — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `5`
- **ID do Lutador (`($40,a1)`):** `7`
- **Handler / Tabela Sequencial (6 Botões):** `$05BD1E` → `$05CB24`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05C07E` → `$05C43A`
- **Precondições (`combat_core.asm`):** No chão (`$10C == 0`), em pé (não agachado, `$101` bit 5 == 0), sem bloqueio (`$10E == 0`) e sem atordoamento.

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **LP (`X`) + MP (`Y`) [segurar]** ≥ 5q | 25 | `$05CB48` | — |
| `0x2D` | Segurar **MP (`Y`) + HP (`Z`) [segurar]** ≥ 5q | 20 | `$05CB52` | — |
| `0x2E` | Segurar **LK (`A`) + MK (`B`) [segurar]** ≥ 5q | 30 | `$05CB5C` | — |
| `0x2F` | Segurar **MK (`B`) + HK (`C`) [segurar]** ≥ 5q | 15 | `$05CB66` | — |
| `0x30` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 1q | 20 | `$05CB70` | — |
| `0x31` | Segurar **Trás** ≥ 5q → Frente → HP (`Z`) | 15 | `$05CB7A` | — |
| `0x32` | Segurar **LK (`A`) + MK (`B`) + HK (`C`) [segurar]** ≥ 5q | 10 | `$05CB90` | — |
| `0x33` | Segurar **Trás** ≥ 5q → Frente → MP (`Y`) | 15 | `$05CB9A` | — |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | HK (`C`) | 25 | `$05C45E` |
| `0x2D` | LK (`A`) | 20 | `$05C466` |
| `0x2E` | LP (`X`) | 30 | `$05C46E` |
| `0x2F` | MK (`B`) | 20 | `$05C476` |
| `0x30` | MP (`Y`) | 20 | `$05C47E` |
| `0x31` | HP (`Z`) | 15 | `$05C486` |
| `0x32` | Cima (U) | 10 | `$05C48E` |
| `0x33` | Baixo (D) | 15 | `$05C496` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |
