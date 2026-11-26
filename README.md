# Illusion of Time Recomp

A native recompilation of **Illusion of Time** (DEU), built on
[snesrecomp](https://github.com/RetroPortingToolKit/snesrecomp).

Das Spiel läuft nativ am PC und wird in **16:9** dargestellt (398×224 statt
256×224): Die Spielwelt, Objekte und NPCs reichen über den ursprünglichen
4:3-Bereich hinaus.

![Südkap](screenshots/2.png)

![Dialog in 16:9](screenshots/3.png)

![Stadt am Wasser](screenshots/4.png)



> **You must legally own a copy of the game.** No ROM data is distributed with
> this project, in the repository or in any release. The recompiled C is
> generated locally from your own copy and is never committed.

## Status

Das Spiel bootet und ist spielbar (Intro, Titel, Menü, Schule, Feldszenen).
Die PAL-Version meldet sich dem Spiel als PAL-Konsole, sonst erscheint die
Fehlermeldung „This game pak is not designed for your Super Famicom or Super
NES“. Der Takt bleibt NTSC-60-Hz.

### 16:9 (Mod-Paket `illusionoftime.widescreen`)

- Breite 398×224, Plugin `src/illusionoftime_widescreen.c`.
- **Feldszenen:** Die Randspalten links und rechts werden aus dem
  Karten-Builder des Spiels (`$C2:B6A6`) offline nachgerechnet, damit der
  erweiterte Rand echte Karteninhalte zeigt statt veralteter Ringpuffer.
- **Objekte/NPCs:** Cull-Hooks erweitern den sichtbaren Bereich, NPCs
  erscheinen auch außerhalb des 4:3-Ausschnitts.
- **Menüs und übrige Szenen:** Randbehandlung per `clamp`.
- Option `edge_policy` (`clamp` / `mirror` / `repeat`); die Umgebungsvariable
  `IOT_WS` überschreibt den Modus (z. B. `IOT_WS=natural`).

### Bekannte Einschränkungen

- Das HUD (SPIELER / DK / GEGNER) bleibt auf den mittleren 4:3-Bereich
  beschränkt.
- Weltkarte / Mode 7 und Zwischensequenzen sind noch nicht angepasst.
- Nur die deutsche Fassung (Rev 1) ist getestet.

## ROM identity

| | |
|---|---|
| File | `Illusion of Time (Germany) (Rev 1).sfc` |
| Publisher | Nintendo (Europa) |
| Developer | Quintet |
| Year | 1995 (PAL) |
| Mapping | hirom |
| Region | DEU (Germany) |
| Coprocessor | none |
| CRC32 | `4bd8e60b` |
| SHA-256 | `039beb46f81ad9e0844ecec420cc78bfdbf2b1ae940adb4fdf08dbf1b55ac7ed` |

`tools/regen.sh` refuses to run against anything else, so a mismatched
revision fails immediately instead of producing subtly wrong output.

## Build

```sh
git submodule update --init --recursive
bash tools/regen.sh --rom /path/to/Illusion of Time (Germany) (Rev 1).sfc
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
```

The ROM does not have to live in the repository — keeping it on your own
drive is the better habit, and `SNESRECOMP_ROM` sets the path once for a
shell. Without either, `tools/regen.sh` finds `Illusion of Time (Germany) (Rev 1).sfc` at the repo root,
then the path the setup wizard recorded in `rom.cfg`; `.gitignore` blocks
both from ever being committed.

`tools/regen.sh` verifies the ROM, generates `src/gen/*.c`, and re-syncs
`recomp/funcs.h`. Re-run it whenever you change anything under `recomp/`.

## Run

```sh
./build/IllusionOfTimeSNESRecomp                     # launcher picks the ROM
./build/IllusionOfTimeSNESRecomp /path/to/Illusion of Time (Germany) (Rev 1).sfc # or name it and skip the launcher
```

With no ROM on the command line the build opens the recomp-ui launcher: a ROM
picker with a verification badge, plus display / audio / input settings. Your
choice is cached in `rom.cfg` beside the executable, so the next launch opens
on it and "Skip launcher on boot" makes it immediate. If the launcher is not
built in (`--no-recomp-ui`), the host falls back to a native file picker.

Either way the ROM is checked against the digests above before anything boots
— a dump that could not have produced this build is refused at the door rather
than mis-executing ten frames in.

## Layout

| Path | What lives there |
|---|---|
| `recomp/` | Analysis input: `bank*.cfg`, `symbols.toml`, generated `funcs.h` |
| `rom_identity.txt` | ROM digests — read by the build, `tools/regen.sh` and CI |
| `src/` | Host code you own: `main.c`, `game_rtl.c` |
| `src/gen/` | Generated C. Never committed — regenerate locally |
| `snesrecomp/` | Framework submodule (owns `lib/recomp-net`, `lib/retcomm-rbengine`) |
| `tools/` | `regen.sh` — the ROM → C pipeline |
| `scripts/` | `package_release.sh` — player-facing zip |
| `framework_pins.txt` | Exact framework commits this project was scaffolded against |

## Entwicklung

Der Debug-Build (`-DSNESRECOMP_ENABLE_TRACE=ON`) startet einen TCP-Debug-Server
auf Port 4377 (Screenshots, Steuerung, Savestates). Der Start mit ROM-Argument
überspringt den Launcher. Das Framework-Patchset liegt in `patches/` und wird
mit `bash tools/apply_framework_patches.sh` angewendet (PAL-Flag und
`cart_readHirom`-Fix).

Allgemeine Regeln:

1. Neue Routinen in `recomp/symbols.toml` eintragen und `tools/regen.sh`
   erneut ausführen (siehe `recomp/README.md`).
2. Nicht aufgelöste indirekte Sprünge nach jedem Lauf zuerst beheben.
3. Nie ein Ergebnis erfinden, um an unbekanntem Code vorbeizukommen, und
   `src/gen/` nie von Hand ändern.

## Multiplayer

Single player.

## License

This project's own source is under the license in `LICENSE`. The framework
carries its own terms — see `snesrecomp/LICENSE` and
`snesrecomp/THIRD_PARTY_ATTRIBUTION.md`. Neither covers the game data, which
is not distributed here.
