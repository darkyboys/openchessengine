# OpenChessEngine

A small, vibecoded, zero-ML C++ chess engine and local HTTP study UI.

Repo: `[https://github.com/darkyboys/openchessengine](https://github.com/darkyboys/openchessengine)`

License: **CC0 1.0 Universal** (public domain dedication)
> **Note**: httplib.h comes in it's own MIT License, Which can be seen in `Third-party-licenses` directory in file `httplib-license.txt`. CC0 1.0 Universal's terms does not apply to it.

## What It Does

* Runs a local HTTP server (`127.0.0.1:8080`) serving a single-page board UI with drag/click moves, right-click arrows/marks, board flip (`F`), FEN/PGN loading, and PGN export.
* Provides three tabs: **Live Tutor** (candidate moves, comments, position summary), **Learn** (heuristic grouping of candidate moves + a step-limited chain preview on the board), and **Game Review** (per-move classifications, ACPL/accuracy, and rough Elo estimates).
* Exposes strength presets (`club`, `intermediate`, `master`, `grandmaster`, `max`) alongside UI hooks for custom search controls.

## Build and Run

Requires a C++17 compiler, `make`, and `httplib.h`(httplib.h comes with the project).

```bash
make
./gui

```

## Technical Information & Specifications

### Engine & Search (`engine.cpp`)

* **Board & rules:** 64-square board representation with castling rights, en passant, promotions, and legality filtering.
* **Evaluation:** Classical hand-written evaluation (material weights, piece-square tables, center control, minor-piece development). No neural networks, ML training, or external weight files.
* **Search:** Alpha-beta / negamax-style tree search with a Zobrist-keyed transposition table, killer move heuristics, MVV-LVA / center-based move ordering, and quiescence search for captures/tactics.
* **Move annotations:** `delta_cp` and `score_cp` from the engine's search are mapped to labels (`Brilliant`, `Great`, `Best`, `Excellent`, `Good`, `Interesting`, `Inaccuracy`, `Mistake`, `Blunder`) and attack/king-threat arrows.

### Game Review & Rating Math (`gui.cpp`)

* **Move review:** Replays plies against `/api/move` (or cached reviews) to tally classifications per side.
* **Accuracy & ACPL:** Caps per-move `delta_cp` (at 600 cp in the UI estimator), averages loss per move (ACPL), and maps ACPL through an exponential curve (`103.1668 * exp(-0.04354 * (acpl / 10)) - 3.1669`, clamped).
* **Estimated rating:** Heuristic curve combining accuracy with penalties for inaccuracies, mistakes, blunders, and blunder rate. It is a rough approximation for comparison, not a calibrated Elo system.

### Learn Tab Chain Tracer (`gui.cpp`)

* Classifies a candidate move from text/score heuristics (*Mate / King Hunt*, *Gain Advantage*, *Break Position*, *Develop & Initiative*).
* Steps forward up to the user's max step limit (`1–8`) by calling `/api/move` and `/api/analyze` along the top continuation, stopping early if no further check/capture/attack vector remains.

### Server & Transport (`gui.cpp`, `httplib.h`)

* Single-threaded or `httplib::Server` routes: `GET /`, `GET /api/legal`, `GET /api/legal-all`, `GET /api/analyze`, `POST /api/move`, `POST /api/engine-move`.
* JSON serialization and parsing in `gui.cpp` use lightweight string helpers rather than a full JSON parser.

### Known Limitations

* Built iteratively with AI assistance ("vibecoded"); expect rough edges and edge-case bugs.
* No Syzygy/tablebase support, no formal threefold-repetition or 50-move draw enforcement in the UI flow, and minimal PGN parsing (no full variation trees or NAG handling).

## License

CC0 1.0 Universal. See [CC0 1.0 legal code](https://creativecommons.org/publicdomain/zero/1.0/legalcode).