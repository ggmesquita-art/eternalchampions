# Movelist — Extração dos Movimentos (RE)

Extração sequencial dos golpes de todos os personagens direto da ROM
(`roms/eternal_champions_us.gen`, US 24 Mbit, SHA-256 `6d8bdaf8…`),
validada dinamicamente no harness.

## Metodologia

1. **Estático** (fonte primária): `disasm/code/*.asm` (regiões convertidas,
   hash-verificadas por `verify.py`) + pseudocódigos Ghidra em
   `reference/rea/decompile-2026-11-18/functions/*.c` + `labels.toml`.
2. **Dinâmico** (validação): debug server TCP (`--port 4378`): input override
   + `read_ram` — injeta a sequência candidata e lê o ID do golpe em RAM.
3. **Registro**: um arquivo por personagem em `docs/movements/`.

## Pontos de entrada (ROM)

| Endereço | Papel |
|---|---|
| `$044002–$04AFFF` | máquinas de estado de golpes (`fight_moves1`) |
| `~$05A000` / `$05A07E` | handler e tabelas de registros de golpe (`ID → ($A8,a5)`) |
| `$05B6B2` (`Combat_CameraTask3`) | decodificador de input (`$FD58/$FD59` → `$9CAC/$9CAE` + bordas `$9CAD/$9CAF`) |
| `$05BC22` / `$05BC38` | despacho sequencial (6 botões) por lutador `(($40,a1) - 3)` → matcher `loc_05C632` |
| `$05BEA4` / `$05BF94` | despacho de atalho 1-botão (`($12A,a1) == 2`, *Special Moves: Easy*) → `loc_05C204` |
| `$05C85E` / `$05BBEC` | Provocação (*Taunt*, `ID 0x35`, custo 10 IS) |
| `$D7E4` / `$968E` | `Sub_StateMachine` e tabelas por personagem (`dat_C124` em `$C124`) |

## Mapeamento Verificado de Controles (`Menu_ButtonConfig` `$02644C`)

- **Socos (`$9CAC`/`$9CAD`, flags `0x4000`/`0x5000`/`0x0200`):** `0x04` = `LP (X)`, `0x02` = `MP (Y)`, `0x01` = `HP (Z)`
- **Chutes (`$9CAE`/`$9CAF`, flags `0x2000`/`0x3000`/`0x0100`):** `0x40` = `LK (A)`, `0x10` = `MK (B)`, `0x20` = `HK (C)`
- **Direções (`0x0400` relativo ao facing / `0x0800` bruto):** `0x01` = Cima (`U`), `0x02` = Baixo (`D`), `0x04` = Trás/`L`, `0x08` = Frente/`R`
- **Bytecode `loc_05C632`:** `[custo_IS (u16), flags0 (u16), arg0 (u16), hold_frames (u16), (flags, arg, win_frames)*, 0x8000 | move_id (u16)]`

## Movelists por Personagem

| ID Seleção (`dat_C124`) | ID ROM (`$40,a1`) | Personagem | Golpes (6-btn / Easy) | Arquivo |
|---:|---:|---|---|---|
| `0` | `3` | Shadow Yamoto | 9 / 9 | [`shadow.md`](shadow.md) |
| `1` | `5` | RAX | 7 / 7 | [`rax.md`](rax.md) |
| `2` | `10` | Jonathan Blade | 8 / 8 | [`blade.md`](blade.md) |
| `3` | `11` | Jetta Maxx | 8 / 8 | [`jetta.md`](jetta.md) |
| `4` | `6` | Slash | 6 / 6 | [`slash.md`](slash.md) |
| `5` | `7` | Trident | 8 / 8 | [`trident.md`](trident.md) |
| `6` | `9` | Xavier Pendragon | 7 / 7 | [`xavier.md`](xavier.md) |
| `7` | `8` | Midknight | 7 / 7 | [`midknight.md`](midknight.md) |
| `8` | `4` | Larcen Tyler | 8 / 8 | [`larcen.md`](larcen.md) |
| `9` | `12` | Eternal Champion *(+5 formas `--unlock-boss`)* | 2 / 2 | [`eternal_champion.md`](eternal_champion.md) |

Flags de anomalia: `⚠️ suspeito` · `🔒 desativado/chain` · `🤫 secreto` · `👤 não mapeado`

## Progresso

- [x] Estrutura e pontos de entrada (`$05BC38`, `$05BF94`, `loc_05C632`, `loc_05C204`)
- [x] A1: matcher de sequência de input (`loc_05C632` + `loc_05C204` decodificados)
- [x] A2: tabelas por personagem (`dat_C124` + índices `0..9` de `$05BC38`/`$05BF94`)
- [x] A3: decodificação completa das 10 tabelas (modo sequencial 6 botões + modo 1 botão)
- [x] B1: probe dinâmico em WRAM (`Shadow ID=0x2D` custo `50` verificado via `IS: 52 -> 2`; `Taunt 0x35` em `$9B22`)
- [x] B2: consolidação por personagem em `docs/movements/*.md`
- [x] B3: auditoria de anomalias/precondições (`Sub_05BC60..Sub_05BE9E`: Jetta `0x31` chain-only / `0x32` ar-agachada; Shadow `0x2C` ar; Larcen `0x32` custo 0; EC 5 formas)
