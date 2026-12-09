# Slash — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `4`
- **ID do Lutador (`($40,a1)`):** `6`
- **Handler / Tabela Sequencial (6 Botões):** `$05BCF6` → `$05CAB4`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05C056` → `$05C3EE`
- **Precondições (`combat_core.asm`):** Somente no chão (`$10C == 0`) e sem atordoamento (`$E7` bit 3 == 0).

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 5q | 20 | `$05CAD0` | — |
| `0x2D` | Segurar **LK (`A`) + HK (`C`) [segurar]** ≥ 1q | 10 | `$05CADA` | — |
| `0x2E` | Segurar **Trás** ≥ 25q → Frente → HP (`Z`) | 12 | `$05CAE4` | — |
| `0x2F` | Segurar **MP (`Y`) + HP (`Z`) [segurar]** ≥ 1q | 20 | `$05CAFA` | — |
| `0x31` | Segurar **Trás** ≥ 5q → Frente → HK (`C`) | 15 | `$05CB04` | — |
| `0x32` | Segurar **LP (`X`) + MP (`Y`)** ≥ 1q | 10 | `$05CB1A` | — |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | LP (`X`) | 20 | `$05C40A` |
| `0x2D` | MK (`B`) | 10 | `$05C412` |
| `0x2E` | MP (`Y`) | 12 | `$05C41A` |
| `0x2F` | LK (`A`) | 20 | `$05C422` |
| `0x31` | HK (`C`) | 15 | `$05C42A` |
| `0x32` | HP (`Z`) | 10 | `$05C432` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |
