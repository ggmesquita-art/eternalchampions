# Shadow Yamoto — Movelist (ROM US)

- **ID na tabela de Seleção (`dat_C124`):** `0`
- **ID do Lutador (`($40,a1)`):** `3`
- **Handler / Tabela Sequencial (6 Botões):** `$05BC88` → `$05C978`
- **Handler / Tabela Fácil (1 Botão, `($12A,a1)==2`):** `$05BFBC` → `$05C29E`
- **Precondições (`combat_core.asm`):** Em pé (não agachada, sem atordoamento); somente ID `0x2C` é permitido no ar (`$10C != 0`).

## Golpes Especiais (Modo Sequencial / 6 Botões)

| Move ID | Entrada (6 Botões) | Custo IS | Endereço ROM | Notas |
|---|---|---:|---|---|
| `0x2C` | Segurar **Baixo (D)** ≥ 5q → Cima (U) → MK (`B`) | 10 | `$05C9A0` | Permitido no ar (`$10C != 0`) e no chão em pé. |
| `0x2D` | Segurar **LK (`A`) + MK (`B`) + HK (`C`) [segurar]** ≥ 2q | 50 | `$05C9B6` | Validado dinamicamente em WRAM (`IS: 52 -> 2`, custo 50). |
| `0x2E` | Segurar **LP (`X`) + MP (`Y`) + HP (`Z`) [segurar]** ≥ 2q | 12 | `$05C9C0` | — |
| `0x2F` | Segurar **Trás** ≥ 1q → Frente → LP (`X`) + MP (`Y`) [borda] | 10 | `$05C9CA` | No modo 1-botão (`$05C2DE/$05C2EA/$05C2F6`), escreve `$9B30` = `10`, `9`, `8` (3 variantes direcionais). |
| `0x30` | Segurar **Trás** ≥ 2q → Frente [exato] → LK (`A`) + MK (`B`) + HK (`C`) [borda] | 20 | `$05C9E0` | — |
| `0x31` | Segurar **Trás** ≥ 1q → Frente → HP (`Z`) | 20 | `$05C9F6` | — |
| `0x32` | Segurar **LK (`A`) + MK (`B`) [segurar]** ≥ 5q | 12 | `$05CA0C` | Três atalhos de combinação de chutes no modo 6-botões (`A+B`, `B+C`, `A+C`). |
| `0x32` | Segurar **MK (`B`) + HK (`C`) [segurar]** ≥ 5q | 12 | `$05CA16` | Três atalhos de combinação de chutes no modo 6-botões (`A+B`, `B+C`, `A+C`). |
| `0x32` | Segurar **LK (`A`) + HK (`C`) [segurar]** ≥ 5q | 12 | `$05CA20` | Três atalhos de combinação de chutes no modo 6-botões (`A+B`, `B+C`, `A+C`). |

## Golpes Especiais (Modo 1 Botão / *Special Moves: Easy*)

| Move ID | Atalho (1 Botão) | Custo IS | Endereço ROM |
|---|---|---:|---|
| `0x2C` | MK (`B`) | 10 | `$05C2C6` |
| `0x2D` | Cima (U) | 50 | `$05C2D2` |
| `0x2F` | LP (`X`) + MP (`Y`) (`$9B30=512`) | 10 | `$05C2DE` |
| `0x2F` | MP (`Y`) + HP (`Z`) (`$9B30=512`) | 10 | `$05C2EA` |
| `0x2F` | MP (`Y`) (`$9B30=512`) | 10 | `$05C2F6` |
| `0x30` | LK (`A`) (`$9B30=32`) | 20 | `$05C302` |
| `0x2E` | HP (`Z`) | 12 | `$05C30E` |
| `0x31` | LP (`X`) | 20 | `$05C31A` |
| `0x32` | HK (`C`) (`$9B30=96`) | 15 | `$05C326` |

## Ação Universal

| Move ID | Entrada | Custo IS | Regra |
|---|---|---:|---|
| `0x35` | `LP (X) + HP (Z)` (6 botões) ou `A+B+C` / toggle (3 botões) | 10 | Provocação (*Taunt*, `loc_05C85E` / `loc_05BBEC`, recarga 15q) |
