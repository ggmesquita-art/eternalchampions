# RAX (R.A.X. Coswell) — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `1`
- **ID do Lutador (`($40,a1)`):** `5`
- **Handler / Tabela Sequencial (6 Botões):** `$05BCCE` → `$05CA2A`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05C02E` → `$05C396`
- **Precondições (`combat_core.asm`):** Somente no chão (`$10C == 0`) e sem atordoamento (`$E7` bit 3 == 0).

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **LK (`A`) + MK (`B`) [segurar]** ≥ 10q | 20 | `$05CA4A` | — |
| `0x2D` | Segurar **Baixo (D)** ≥ 15q → Cima (U) → MK (`B`) | 10 | `$05CA54` | — |
| `0x2E` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 2q | 15 | `$05CA6A` | — |
| `0x2F` | Segurar **LK (`A`) + MK (`B`) + HK (`C`) [segurar]** ≥ 2q | 15 | `$05CA74` | — |
| `0x30` | Segurar **Trás** ≥ 25q → Frente → HK (`C`) | 20 | `$05CA7E` | — |
| `0x31` | Segurar **LK (`A`) + HK (`C`) [segurar]** ≥ 15q | 15 | `$05CA94` | — |
| `0x32` | Segurar **Trás** ≥ 2q → Frente → LK (`A`) | 15 | `$05CA9E` | — |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | HP (`Z`) | 20 | `$05C3B6` |
| `0x2D` | HK (`C`) | 10 | `$05C3BE` |
| `0x2E` | MP (`Y`) | 15 | `$05C3C6` |
| `0x2F` | MK (`B`) | 15 | `$05C3CE` |
| `0x30` | LK (`A`) | 20 | `$05C3D6` |
| `0x31` | Cima (U) | 15 | `$05C3DE` |
| `0x32` | LP (`X`) | 15 | `$05C3E6` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |
