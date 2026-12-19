# OpenChessEngine

A small, vibecoded, zero-ML C++ chess engine and local HTTP study UI.

Repo: `[https://github.com/darkyboys/openchessengine](https://github.com/darkyboys/openchessengine)`

License: **CC0 1.0 Universal** (public domain dedication)
> **Note**: httplib.h comes in it's own MIT License, Which can be seen in `Third-party-licenses` directory in file `httplib-license.txt`. CC0 1.0 Universal's terms does not apply to it.

## What It Does

* Runs a local HTTP server (`127.0.0.1:8080`) serving a single-page board UI with drag/click moves, right-click arrows/marks, board flip (`F`), FEN/PGN loading, and PGN export.
* Provides three tabs: **Live Tutor** (candidate moves, comments, position summary), **Learn** (heuristic grouping of candidate moves + a step-limited chain preview on the board), and **Game Review** (per-move classifications, ACPL/accuracy, and rough Elo estimates).
* Exposes strength presets (`club`, `intermediate`, `master`, `grandmaster`, `max`) alongside UI hooks for custom search controls.

## GUI Features

* **Board & Piece Interaction**
* Supports both drag-and-drop (with a floating ghost piece) and click-to-move, fetching legal target squares from `/api/legal` to draw move dots and capture rings.
* Highlights the selected square, last-moved origin/destination squares, and right-clicked square marks.
* Includes a board-flip control (`Flip Board` / `⇅ Flip` button and the `F` keyboard shortcut) that remaps square coordinates, rank/file labels, and SVG arrow endpoints.
* Offers four built-in color themes (`Green`, `Walnut`, `Slate`, `Coral`) applied via CSS custom properties.


* **Annotations & Evaluation Bar**
* Draws tapered SVG arrows over an `800x800` overlay for engine suggestions, attack/king vectors, move chains, and user right-click drawings (with `Shift`, `Alt`, and `Ctrl` color modifiers).
* Displays a vertical evaluation bar and centipawn readout from White's perspective (or `OFF` when Live analysis is toggled off).
* Provides **Attack Plan** to highlight the top candidate move alongside its associated attack arrows, plus **Clear All** to wipe arrows, marks, and selection state.


* **Game Modes, Playback & Navigation**
* Supports **Analysis Board**, **Play Engine (White)**, and **Play Engine (Black)** modes, automatically flipping the board for Black and requesting `/api/engine-move` replies when it is the engine's turn.
* Includes transport controls (`|◀ Start`, `◀ Prev`, `Next ▶`, `End ▶|`), a clickable ply history strip, **Undo**, **Reset**, and keyboard shortcuts (`ArrowLeft`, `ArrowRight`, `Home`, `End`, `F`).


* **FEN & PGN Handling**
* Lets you load arbitrary positions via the FEN input bar and toggle a collapsible PGN drawer to paste/load games or export/download the current game as a `.pgn` file.
* Strips bracket headers, comments, move numbers, and results when importing PGNs, extracts `WhiteElo` and `BlackElo` headers when present, and matches SAN/UCI tokens against `/api/legal-all`.


* **Position Briefing & Coach Banner**
* Renders a compact position summary above the coach callout showing side to move, fullmove number, rough material balance, center occupancy, and the primary attack vector.
* Updates the coach banner with the active move's classification symbol, label, and comment when stepping through history.


* **Live Tutor Tab**
* Lists ranked candidate moves from `/api/analyze` as clickable cards with classification badges, centipawn evaluation, `delta_cp` loss, coaching notes, ideas, and warnings.
* Clicking a candidate card projects its move arrow and attack vectors onto the board.


* **Learn Tab**
* Groups up to five candidate moves into heuristic buckets (*Mate / King Hunt*, *Gain Advantage*, *Break Position*, *Develop & Initiative*) so they can be inspected mid-game.
* Includes a **Max Chain Steps** input (`1–8`), **Trace Top Idea**, and **Clear Chain** to step along a continuation using `/api/move` and `/api/analyze`, drawing numbered step badges and arrows until the limit or early-stop condition is hit.


* **Game Review Tab**
* Runs **Analyze Game** across all plies (reusing cached reviews or calling `/api/move` at `intermediate` strength) to populate a summary card, classification counts table for White and Black, and clickable key-move pills (`!!`, `!`, `?`, `??`).
* Computes per-side ACPL, exponential accuracy percentage, and heuristic game ratings (shown alongside `WhiteElo` / `BlackElo` headers if loaded), followed by a scrollable per-move review list.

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
