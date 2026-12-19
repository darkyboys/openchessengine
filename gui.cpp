#include "httplib.h"
#include <array>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

namespace oce {
struct AttackArrow {
    std::string from;
    std::string to;
    std::string kind;
    std::string note;
};
struct RankedMove {
    std::string uci;
    int score_cp = 0;
    int delta_cp = 0;
    std::string classification;
    std::string symbol;
    std::string color;
    std::string comment;
    std::vector<std::string> ideas;
    std::vector<std::string> warnings;
    std::vector<AttackArrow> attacks;
};
struct Position {
    std::array<int, 64> board{};
    bool white_to_move = true;
    std::string castling = "KQkq";
    std::string ep = "-";
    int halfmove = 0;
    int fullmove = 1;
    static Position from_fen(const std::string& fen);
    std::string to_fen() const;
};
struct MoveResult {
    bool ok = false;
    std::string error;
    Position next_pos;
    RankedMove played_review;
    RankedMove best_alternative;
};
int strength_to_depth(const std::string& strength);
std::vector<RankedMove> analyze_position(const Position& pos, int depth = 3, int top_n = 8);
MoveResult apply_uci_move(const Position& pos, const std::string& uci, int depth = 3);
std::string pick_engine_move_for_strength(const Position& pos, const std::string& strength);
std::vector<std::string> legal_targets_from_square(const Position& pos, const std::string& sq_alg);
std::vector<std::string> all_legal_moves_uci(const Position& pos);
}

static std::string json_escape(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else out += c;
    }
    return out;
}

static std::string ranked_to_json(const oce::RankedMove& m) {
    std::ostringstream oss;
    oss << "{"
        << "\"uci\":\"" << json_escape(m.uci) << "\","
        << "\"score_cp\":" << m.score_cp << ","
        << "\"delta_cp\":" << m.delta_cp << ","
        << "\"classification\":\"" << json_escape(m.classification) << "\","
        << "\"symbol\":\"" << json_escape(m.symbol) << "\","
        << "\"color\":\"" << json_escape(m.color) << "\","
        << "\"comment\":\"" << json_escape(m.comment) << "\","
        << "\"ideas\":[";
    for (size_t j = 0; j < m.ideas.size(); ++j) { if (j) oss << ","; oss << "\"" << json_escape(m.ideas[j]) << "\""; }
    oss << "],\"warnings\":[";
    for (size_t j = 0; j < m.warnings.size(); ++j) { if (j) oss << ","; oss << "\"" << json_escape(m.warnings[j]) << "\""; }
    oss << "],\"attacks\":[";
    for (size_t j = 0; j < m.attacks.size(); ++j) {
        if (j) oss << ",";
        oss << "{\"from\":\"" << json_escape(m.attacks[j].from) << "\",\"to\":\"" << json_escape(m.attacks[j].to)
            << "\",\"kind\":\"" << json_escape(m.attacks[j].kind) << "\",\"note\":\"" << json_escape(m.attacks[j].note) << "\"}";
    }
    oss << "]}";
    return oss.str();
}

static std::string extract_json_string(const std::string& body, const std::string& key) {
    std::string needle = "\"" + key + "\"";
    auto p = body.find(needle);
    if (p == std::string::npos) return "";
    p = body.find(':', p + needle.size());
    if (p == std::string::npos) return "";
    p = body.find('"', p + 1);
    if (p == std::string::npos) return "";
    std::string out;
    for (size_t i = p + 1; i < body.size(); ++i) {
        if (body[i] == '\\' && i + 1 < body.size()) { out += body[++i]; continue; }
        if (body[i] == '"') break;
        out += body[i];
    }
    return out;
}

static const char* INDEX_HTML = R"HTML(<!doctype html>
<html lang="en">
<head>
<meta charset="utf-8"/>
<title>OpenChessEngine — Game Review & Learning Studio</title>
<style>
  :root {
    --bg:#121316; --glass:rgba(30,33,40,.72); --glass-2:rgba(18,20,25,.78);
    --border:rgba(255,255,255,.11); --text:#f5f6f8; --muted:#a4abb8;
    --light:#edeed4; --dark:#769656; --accent:#81b64c; --cl:#769656; --cd:#edeed4;
  }
  * { box-sizing:border-box; font-family:"Inter",system-ui,-apple-system,Segoe UI,Roboto,sans-serif; }
  body {
    margin:0; min-height:100vh; color:var(--text);
    background:
      radial-gradient(circle at 15% 12%, rgba(129,182,76,.16), transparent 40%),
      radial-gradient(circle at 85% 20%, rgba(27,172,166,.14), transparent 45%),
      var(--bg);
    display:flex; gap:22px; padding:20px; justify-content:center; align-items:flex-start;
  }
  .board-wrap { display:flex; flex-direction:column; gap:10px; }
  .board-row { display:flex; gap:12px; align-items:stretch; }
  .eval-bar { width:24px; background:var(--glass-2); backdrop-filter:blur(14px); border-radius:99px; overflow:hidden; display:flex; flex-direction:column-reverse; border:1px solid var(--border); }
  .eval-fill { background:linear-gradient(180deg,#ffffff,#dce1e8); width:100%; height:50%; transition:height .35s cubic-bezier(.22,1,.36,1); }
  .eval-bar.hidden { opacity:.2; }
  .board-stage { position:relative; width:560px; height:560px; border-radius:14px; overflow:hidden; box-shadow:0 24px 60px rgba(0,0,0,.62); border:1px solid rgba(255,255,255,.16); user-select:none; }
  .board { display:grid; grid-template-columns:repeat(8,1fr); grid-template-rows:repeat(8,1fr); width:100%; height:100%; }
  .sq { display:flex; align-items:center; justify-content:center; position:relative; cursor:pointer; transition:background .15s ease; }
  .sq.light { background:var(--light); color:var(--cl); }
  .sq.dark { background:var(--dark); color:var(--cd); }
  .sq.sel { background:#f6f669 !important; }
  .sq.last { background:rgba(246,246,105,.38); }
  .sq.rmark { box-shadow:inset 0 0 0 4px rgba(235,97,80,.92); background:rgba(235,97,80,.42) !important; }
  .dot { width:27%; height:27%; border-radius:50%; background:rgba(18,20,25,.34); pointer-events:none; z-index:4; }
  .ring { position:absolute; inset:8%; border-radius:50%; border:6px solid rgba(18,20,25,.42); pointer-events:none; z-index:4; }
  .coord { position:absolute; font-size:10px; font-weight:800; opacity:.78; pointer-events:none; }
  .coord.file { bottom:3px; right:5px; }
  .coord.rank { top:3px; left:5px; }
  .sq svg.piece { width:88%; height:88%; pointer-events:none; }
  .drag-ghost { position:fixed; width:76px; height:76px; pointer-events:none; z-index:999; transform:translate(-50%,-50%); display:none; filter:drop-shadow(0 12px 18px rgba(0,0,0,.45)); }
  .move-icon { position:absolute; top:-3px; right:-3px; z-index:12; min-width:24px; height:24px; padding:0 5px; border-radius:99px; display:flex; align-items:center; justify-content:center; font-size:11px; font-weight:900; color:#111; box-shadow:0 4px 12px rgba(0,0,0,.45); border:2px solid #121316; pointer-events:none; }
  .chain-badge { position:absolute; top:4px; left:4px; z-index:13; width:22px; height:22px; border-radius:999px; display:flex; align-items:center; justify-content:center; font-size:11px; font-weight:900; color:#101214; background:#1baca6; border:2px solid #121316; box-shadow:0 3px 10px rgba(0,0,0,.45); pointer-events:none; }
  svg.arrows { position:absolute; inset:0; width:100%; height:100%; pointer-events:none; z-index:10; filter:drop-shadow(0 4px 8px rgba(0,0,0,.35)); }
  .transport { display:flex; gap:8px; justify-content:center; padding-left:36px; }
  .transport button { min-width:66px; justify-content:center; display:inline-flex; font-size:13px; }
  .panel { width:535px; background:var(--glass); backdrop-filter:blur(18px); -webkit-backdrop-filter:blur(18px); border-radius:16px; padding:16px; display:flex; flex-direction:column; gap:10px; border:1px solid var(--border); box-shadow:0 20px 50px rgba(0,0,0,.45); }
  h1 { margin:0; font-size:18px; display:flex; justify-content:space-between; align-items:center; }
  .tabs { display:flex; gap:6px; background:var(--glass-2); padding:4px; border-radius:10px; border:1px solid var(--border); }
  .tab { flex:1; background:transparent; color:var(--muted); border-radius:8px; padding:7px 10px; font-weight:700; }
  .tab.active { background:var(--accent); color:#121410; }
  .row { display:flex; flex-wrap:wrap; gap:6px; align-items:center; }
  button, select { background:var(--accent); color:#121410; border:0; border-radius:9px; padding:7px 11px; font-weight:700; cursor:pointer; font-size:12px; transition:transform .12s ease, filter .18s ease; }
  button:hover { transform:translateY(-1px); filter:brightness(1.06); }
  button.sec, select { background:rgba(255,255,255,.09); color:var(--text); border:1px solid var(--border); }
  .toggle { display:inline-flex; align-items:center; gap:6px; font-size:12px; background:var(--glass-2); padding:6px 10px; border-radius:9px; border:1px solid var(--border); cursor:pointer; }
  textarea, input[type=text], input[type=number] { background:var(--glass-2); color:var(--text); border:1px solid var(--border); border-radius:9px; padding:7px 10px; font-size:12px; outline:none; }
  input[type=text] { width:100%; }
  input[type=number] { width:72px; }
  .coach { background:rgba(129,182,76,.12); border:1px solid rgba(129,182,76,.28); border-left:4px solid var(--accent); padding:10px 12px; border-radius:10px; font-size:12.5px; line-height:1.45; }
  .brief { background:var(--glass-2); border:1px solid var(--border); border-radius:10px; padding:9px 12px; font-size:12px; line-height:1.45; }
  .history { display:flex; flex-wrap:wrap; gap:5px; background:var(--glass-2); padding:8px; border-radius:10px; max-height:80px; overflow-y:auto; font-size:12px; border:1px solid var(--border); }
  .ply { padding:3px 8px; border-radius:6px; background:rgba(255,255,255,.06); cursor:pointer; }
  .ply.active { outline:2px solid var(--accent); background:rgba(129,182,76,.22); }
  .moves { display:flex; flex-direction:column; gap:7px; max-height:245px; overflow-y:auto; }
  .card { background:var(--glass-2); border-radius:10px; padding:9px 12px; border-left:4px solid var(--accent); border-top:1px solid var(--border); border-right:1px solid var(--border); border-bottom:1px solid var(--border); cursor:pointer; }
  .badge { font-size:11px; font-weight:800; padding:2px 8px; border-radius:99px; color:#111; margin-left:6px; }
  .note { font-size:12px; color:#dfe3ea; margin:2px 0; }
  .warn { font-size:12px; color:#ffa459; margin:2px 0; }
  .hint { font-size:11px; color:var(--muted); }
  .pgn-box { display:none; flex-direction:column; gap:6px; background:var(--glass-2); padding:10px; border-radius:10px; border:1px solid var(--border); }
  .pgn-box.open { display:flex; }
  .summary-hero { background:var(--glass-2); border:1px solid var(--border); border-radius:12px; padding:12px; display:flex; flex-direction:column; gap:8px; }
  .elo-grid { display:grid; grid-template-columns:1fr 1fr; gap:8px; }
  .elo-box { background:rgba(255,255,255,.05); border:1px solid var(--border); border-radius:9px; padding:8px 10px; }
  .elo-num { font-size:20px; font-weight:900; color:var(--accent); }
  .stat-table { width:100%; border-collapse:collapse; font-size:12px; }
  .stat-table th, .stat-table td { padding:5px 7px; border-bottom:1px solid rgba(255,255,255,.07); text-align:left; }
  .pill-row { display:flex; flex-wrap:wrap; gap:5px; }
  .pill { font-size:11px; padding:3px 7px; border-radius:6px; background:rgba(255,255,255,.08); cursor:pointer; }
  .lesson-tag { display:inline-block; font-size:10.5px; font-weight:800; padding:2px 7px; border-radius:999px; margin-bottom:4px; color:#111; }
</style>
</head>
<body>
  <div id="dragGhost" class="drag-ghost"></div>
  <div class="board-wrap">
    <div class="board-row">
      <div id="evalBar" class="eval-bar"><div id="evalFill" class="eval-fill"></div></div>
      <div id="stage" class="board-stage" oncontextmenu="return false;">
        <div id="board" class="board"></div>
        <svg id="arrows" class="arrows" viewBox="0 0 800 800"></svg>
      </div>
    </div>
    <div class="transport">
      <button class="sec" onclick="goStart()" title="Start of game">|◀ Start</button>
      <button class="sec" onclick="stepPrev()" title="Previous move (Left Arrow)">◀ Prev</button>
      <button class="sec" onclick="stepNext()" title="Next move (Right Arrow)">Next ▶</button>
      <button class="sec" onclick="goEnd()" title="End of game">End ▶|</button>
      <button class="sec" onclick="flipBoard()" title="Flip board (F)">⇅ Flip</button>
    </div>
  </div>
  <div class="panel">
    <h1><span>OpenChessEngine</span><span id="evalText" class="hint">0.00</span></h1>
    <div class="tabs">
      <button id="tabTutor" class="tab active" onclick="switchTab('tutor')">Live Tutor</button>
      <button id="tabLearn" class="tab" onclick="switchTab('learn')">Learn</button>
      <button id="tabReview" class="tab" onclick="switchTab('review')">Game Review</button>
    </div>
    <div class="row">
      <select id="modeSelect" onchange="onModeChange()">
        <option value="analysis">Analysis Board</option>
        <option value="white">Play Engine (White)</option>
        <option value="black">Play Engine (Black)</option>
      </select>
      <select id="strengthSelect" onchange="analyzeCurrent()">
        <option value="club">Club ~1200</option>
        <option value="intermediate">Intermediate ~1700</option>
        <option value="master" selected>Master ~2300</option>
        <option value="grandmaster">Grandmaster ~2800</option>
        <option value="max">Engine Max</option>
      </select>
      <select id="themeSelect" onchange="onThemeChange()">
        <option value="green">Green</option>
        <option value="wood">Walnut</option>
        <option value="slate">Slate</option>
        <option value="sand">Coral</option>
      </select>
      <label class="toggle"><input id="liveAnalysis" type="checkbox" checked onchange="analyzeCurrent()"/> Live</label>
    </div>
    <div class="row">
      <button onclick="runFullGameReview()">Analyze Game</button>
      <button class="sec" onclick="showAttackPlan()">Attack Plan</button>
      <button class="sec" onclick="undoMove()">Undo</button>
      <button class="sec" onclick="flipBoard()">Flip Board</button>
      <button class="sec" onclick="resetGame()">Reset</button>
      <button class="sec" onclick="clearAllAnnotations()">Clear All</button>
      <button class="sec" onclick="togglePgn()">PGN</button>
    </div>
    <div id="pgnBox" class="pgn-box">
      <textarea id="pgnText" rows="4" placeholder="Paste Chess.com / Lichess PGN here..."></textarea>
      <div class="row">
        <button onclick="loadPgn()">Load & Review PGN</button>
        <button class="sec" onclick="exportPgn()">Export PGN</button>
      </div>
    </div>
    <div class="row">
      <input id="fenInput" type="text"/>
      <button class="sec" onclick="loadFen()">Load FEN</button>
    </div>
    <div id="posBrief" class="brief">Position briefing loads with live analysis.</div>
    <div id="coachComment" class="coach">Play a move, load a PGN, or open <strong>Learn</strong> for live idea chains.</div>

    <div id="viewTutor">
      <div id="history" class="history"></div>
      <div id="moves" class="moves"></div>
    </div>

    <div id="viewLearn" style="display:none;flex-direction:column;gap:10px;">
      <div class="row">
        <span class="hint">Max Chain Steps:</span>
        <input id="chainLimit" type="number" min="1" max="8" value="4" onchange="renderLearnTab()"/>
        <button class="sec" onclick="buildIdeaChain(lastAnalysis[0])">Trace Top Idea</button>
        <button class="sec" onclick="clearChainOverlay()">Clear Chain</button>
      </div>
      <div id="learnCards" class="moves"></div>
    </div>

    <div id="viewReview" style="display:none;flex-direction:column;gap:10px;">
      <div id="reviewSummary" class="summary-hero">
        <div class="hint">Click <strong>Analyze Game</strong> or load a PGN to compute Elo estimates, verdict, and full classification stats.</div>
      </div>
      <div id="reviewKeyMoves" class="pill-row"></div>
      <div id="reviewList" class="moves"></div>
    </div>
  </div>
<script>
const START = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
const CATS = ["Brilliant","Great","Best","Excellent","Good","Interesting","Inaccuracy","Mistake","Blunder"];
const SYMS = {Brilliant:"!!",Great:"!",Best:"★",Excellent:"✓",Good:"•",Interesting:"!?",Inaccuracy:"?!",Mistake:"?",Blunder:"??"};
const COLS = {Brilliant:"#1baca6",Great:"#5c8bb0",Best:"#81b64c",Excellent:"#96bc4b",Good:"#a3b88c",Interesting:"#7c9ab6",Inaccuracy:"#f7c631",Mistake:"#ffa459",Blunder:"#fa412d"};
const THEMES = {
  green:{light:'#edeed4',dark:'#769656',cl:'#769656',cd:'#edeed4'},
  wood:{light:'#f0d9b5',dark:'#b58863',cl:'#b58863',cd:'#f0d9b5'},
  slate:{light:'#dce3eb',dark:'#4b6584',cl:'#4b6584',cd:'#dce3eb'},
  sand:{light:'#f7e6d5',dark:'#c96d5b',cl:'#c96d5b',cd:'#f7e6d5'}
};

let history=[{fen:START,uci:"",san:"",review:null,best:null}];
let viewIdx=0, flipped=false, selected=null, legalDots=new Set();
let userArrows=[], engineArrows=[], chainArrows=[], chainBadges=[], rightMarks=new Set(), rDragFrom=null;
let dragState=null, engineThinking=false, lastAnalysis=[], activeTab="tutor", pgnElos={White:null,Black:null};

function switchTab(t){
  activeTab=t;
  document.getElementById('tabTutor').classList.toggle('active',t==='tutor');
  document.getElementById('tabLearn').classList.toggle('active',t==='learn');
  document.getElementById('tabReview').classList.toggle('active',t==='review');
  document.getElementById('viewTutor').style.display=t==='tutor'?'flex':'none';
  document.getElementById('viewTutor').style.flexDirection='column';
  document.getElementById('viewTutor').style.gap='10px';
  document.getElementById('viewLearn').style.display=t==='learn'?'flex':'none';
  document.getElementById('viewReview').style.display=t==='review'?'flex':'none';
  if(t==='learn')renderLearnTab();
}

function pieceSvg(ch, cls="piece") {
  if (!ch) return '';
  const isW=ch===ch.toUpperCase(), fill=isW?'#fffdf7':'#26292e', shade=isW?'#e3dfd3':'#3d424a', stroke=isW?'#141618':'#090a0c', rim=isW?'#fff':'#6c7480', t=ch.toLowerCase();
  if (t==='p') return `<svg class="${cls}" viewBox="0 0 64 64"><circle cx="32" cy="21" r="9.5" fill="${fill}" stroke="${stroke}" stroke-width="2.8"/><path d="M23 34h18l4.5 14.5h-27L23 34z" fill="${fill}" stroke="${stroke}" stroke-width="2.8"/><rect x="14" y="49" width="36" height="6.5" rx="2.5" fill="${shade}" stroke="${stroke}" stroke-width="2.6"/></svg>`;
  if (t==='r') return `<svg class="${cls}" viewBox="0 0 64 64"><path d="M16 14h7v5.5h5.5V14h7v5.5H41V14h7v10l-4.5 4.5V48h-23V28.5L16 24V14z" fill="${fill}" stroke="${stroke}" stroke-width="2.8"/><path d="M21 28.5h22" stroke="${rim}" stroke-width="2"/><rect x="13" y="48.5" width="38" height="7" rx="2.5" fill="${shade}" stroke="${stroke}" stroke-width="2.6"/></svg>`;
  if (t==='n') return `<svg class="${cls}" viewBox="0 0 64 64"><path d="M20 48c0-10 2-17 7-22l-5-3 9-12 4 3c9 0 16 7 16 18 0 8-3 13-5 16l2 2H20z" fill="${fill}" stroke="${stroke}" stroke-width="2.8"/><circle cx="33" cy="20" r="2.3" fill="${stroke}"/><rect x="14" y="48.5" width="36" height="7" rx="2.5" fill="${shade}" stroke="${stroke}" stroke-width="2.6"/></svg>`;
  if (t==='b') return `<svg class="${cls}" viewBox="0 0 64 64"><circle cx="32" cy="11.5" r="4.2" fill="${fill}" stroke="${stroke}" stroke-width="2.5"/><path d="M32 16.5c-8.5 7-12 16-10 31.5h20c2-15.5-1.5-24.5-10-31.5z" fill="${fill}" stroke="${stroke}" stroke-width="2.8"/><path d="M27 29l10 8M36 27l-5 5" stroke="${stroke}" stroke-width="2.6" stroke-linecap="round"/><rect x="14" y="48.5" width="36" height="7" rx="2.5" fill="${shade}" stroke="${stroke}" stroke-width="2.6"/></svg>`;
  if (t==='q') return `<svg class="${cls}" viewBox="0 0 64 64"><circle cx="12" cy="22" r="3.6" fill="${shade}" stroke="${stroke}" stroke-width="2.2"/><circle cx="22" cy="16" r="3.8" fill="${shade}" stroke="${stroke}" stroke-width="2.2"/><circle cx="32" cy="13" r="4.2" fill="${fill}" stroke="${stroke}" stroke-width="2.2"/><circle cx="42" cy="16" r="3.8" fill="${shade}" stroke="${stroke}" stroke-width="2.2"/><circle cx="52" cy="22" r="3.6" fill="${shade}" stroke="${stroke}" stroke-width="2.2"/><path d="M13 26l7.5 22h23L51 26l-10 10-9-13-9 13-10-10z" fill="${fill}" stroke="${stroke}" stroke-width="2.8"/><rect x="14" y="48.5" width="36" height="7" rx="2.5" fill="${shade}" stroke="${stroke}" stroke-width="2.6"/></svg>`;
  return `<svg class="${cls}" viewBox="0 0 64 64"><path d="M32 8v12M25.5 14h13" stroke="${stroke}" stroke-width="4.2" stroke-linecap="round"/><path d="M21 48c-4-7-5-17 4-23 4-2.8 10-2.8 14 0 9 6 8 16 4 23H21z" fill="${fill}" stroke="${stroke}" stroke-width="2.8"/><path d="M32 25v23" stroke="${stroke}" stroke-width="2.4"/><rect x="14" y="48.5" width="36" height="7" rx="2.5" fill="${shade}" stroke="${stroke}" stroke-width="2.6"/></svg>`;
}

function onThemeChange(){ const t=THEMES[document.getElementById('themeSelect').value]||THEMES.green, s=document.documentElement.style; s.setProperty('--light',t.light); s.setProperty('--dark',t.dark); s.setProperty('--cl',t.cl); s.setProperty('--cd',t.cd); }
function sqToCoords(alg){ let f=alg.charCodeAt(0)-97, r=parseInt(alg[1],10)-1; if(flipped){f=7-f; r=7-r;} return {x:f*100+50,y:(7-r)*100+50}; }
function buildTaperedArrow(fromAlg, toAlg, color, opacity){
  const p1=sqToCoords(fromAlg), p2=sqToCoords(toAlg), dx=p2.x-p1.x, dy=p2.y-p1.y, len=Math.hypot(dx,dy)||1;
  const ux=dx/len, uy=dy/len, px=-uy, py=ux, start=Math.min(20,len*.18), headLen=Math.min(34,len*.38), shaftEnd=len-headLen;
  const sx=p1.x+ux*start, sy=p1.y+uy*start, ex=p1.x+ux*shaftEnd, ey=p1.y+uy*shaftEnd, tx=p1.x+ux*(len-10), ty=p1.y+uy*(len-10);
  const w1=7.5, w2=11.5, hw=24;
  const pts=[`${(sx+px*w1).toFixed(1)},${(sy+py*w1).toFixed(1)}`,`${(ex+px*w2).toFixed(1)},${(ey+py*w2).toFixed(1)}`,`${(ex+px*hw).toFixed(1)},${(ey+py*hw).toFixed(1)}`,`${tx.toFixed(1)},${ty.toFixed(1)}`,`${(ex-px*hw).toFixed(1)},${(ey-py*hw).toFixed(1)}`,`${(ex-px*w2).toFixed(1)},${(ey-py*w2).toFixed(1)}`,`${(sx-px*w1).toFixed(1)},${(sy-py*w1).toFixed(1)}`].join(' ');
  return `<polygon points="${pts}" fill="${color}" opacity="${opacity}"/>`;
}
function renderArrows(){ const svg=document.getElementById('arrows'), live=document.getElementById('liveAnalysis').checked; const active=[...(live?engineArrows:[]),...chainArrows,...userArrows]; svg.innerHTML=active.map(a=>buildTaperedArrow(a.from,a.to,a.color,a.opacity||.88)).join(''); }
function currentEntry(){ return history[viewIdx]; }
function getMode(){ return document.getElementById('modeSelect').value; }
function getStrength(){ return document.getElementById('strengthSelect').value; }
function isEngineTurn(fen){ const m=getMode(); if(m==='analysis')return false; const wt=fen.split(' ')[1]!=='b'; return (m==='white'&&!wt)||(m==='black'&&wt); }
function parseBoard(fen){ const rows=fen.split(' ')[0].split('/'), g=[]; for(let r=0;r<8;r++){const row=[]; for(const c of rows[r]){if(c>='1'&&c<='8')for(let k=0;k<+c;k++)row.push('');else row.push(c);} g.push(row);} return g; }
function sqFromClientXY(x,y){ const rect=document.getElementById('board').getBoundingClientRect(); let vf=Math.floor((x-rect.left)/rect.width*8), vr=Math.floor((y-rect.top)/rect.height*8); if(vf<0||vf>7||vr<0||vr>7)return null; const r=flipped?7-vr:vr, f=flipped?7-vf:vf; return String.fromCharCode(97+f)+(8-r); }

async function loadDots(fen, sq){ const res=await fetch('/api/legal?fen='+encodeURIComponent(fen)+'&sq='+encodeURIComponent(sq)); legalDots=new Set(await res.json()); renderBoard(); }

function updatePositionBrief(fen, analysis){
  const parts=fen.split(' '), turn=parts[1]==='b'?'Black':'White', moveNum=parts[5]||'1';
  const grid=parseBoard(fen);
  const val={p:1,n:3,b:3.2,r:5,q:9};
  let wMat=0,bMat=0,centerW=0,centerB=0;
  for(let r=0;r<8;r++)for(let f=0;f<8;f++){
    const p=grid[r][f]; if(!p)continue;
    const t=p.toLowerCase(), isW=p===p.toUpperCase();
    if(val[t]){if(isW)wMat+=val[t];else bMat+=val[t];}
    if((r===3||r===4)&&(f===3||f===4)){if(isW)centerW++;else centerB++;}
  }
  const diff=(wMat-bMat).toFixed(1);
  const matText=diff>0?`White +${diff}`:(diff<0?`Black +${Math.abs(diff)}`:'Equal material');
  const top=analysis && analysis[0];
  const threatText=top && top.attacks && top.attacks.length ? `Active vector: ${top.attacks[0].from}→${top.attacks[0].to} (${top.attacks[0].note}).` : 'No immediate hanging target—focus on king safety, files, and central breaks.';
  document.getElementById('posBrief').innerHTML=
    `<strong>Move ${moveNum} · ${turn} to move</strong> · ${matText} · Center pawns/pieces: W ${centerW} / B ${centerB}<br><span class="hint">${threatText}</span>`;
}

function syncCoachBanner(){
  const entry=currentEntry(), el=document.getElementById('coachComment');
  if(viewIdx===0){ el.innerHTML='Starting position. Play a move, step with <strong>Next ▶</strong>, or open <strong>Learn</strong> to trace idea chains.'; return; }
  const r=entry.review, label=entry.san||entry.uci;
  if(!r){ el.innerHTML=`Move <strong>${label}</strong> played. Click <strong>Analyze Game</strong> for full move comments.`; return; }
  el.style.borderLeftColor=r.color||'#81b64c';
  el.innerHTML=`<strong>${r.symbol} ${r.classification} (${label}):</strong> ${r.comment||'Solid move.'}`;
}

function renderBoard(){
  const entry=currentEntry(), live=document.getElementById('liveAnalysis').checked;
  document.getElementById('fenInput').value=entry.fen;
  const grid=parseBoard(entry.fen), el=document.getElementById('board'); el.innerHTML='';
  const lastUci=entry.uci||'', lastDest=lastUci.slice(2,4);

  for(let vr=0;vr<8;vr++) for(let vf=0;vf<8;vf++){
    const r=flipped?7-vr:vr, f=flipped?7-vf:vf, alg=String.fromCharCode(97+f)+(8-r), piece=grid[r][f];
    const sq=document.createElement('div'); sq.className='sq '+((r+f)%2===0?'light':'dark');
    if(selected===alg)sq.classList.add('sel');
    if(lastUci&&(lastUci.slice(0,2)===alg||lastDest===alg))sq.classList.add('last');
    if(rightMarks.has(alg))sq.classList.add('rmark');
    if(!(dragState&&dragState.moved&&dragState.from===alg))sq.innerHTML=pieceSvg(piece);
    if(legalDots.has(alg)){const mk=document.createElement('div');mk.className=piece?'ring':'dot';sq.appendChild(mk);}
    if(vr===7){const c=document.createElement('span');c.className='coord file';c.textContent=alg[0];sq.appendChild(c);}
    if(vf===0){const c=document.createElement('span');c.className='coord rank';c.textContent=alg[1];sq.appendChild(c);}
    if(live&&entry.review&&lastDest===alg){const ic=document.createElement('div');ic.className='move-icon';ic.style.background=entry.review.color;ic.title=entry.review.classification;ic.textContent=entry.review.symbol;sq.appendChild(ic);}
    const cb=chainBadges.find(b=>b.sq===alg);
    if(cb){const badge=document.createElement('div');badge.className='chain-badge';badge.style.background=cb.color||'#1baca6';badge.textContent=cb.step;sq.appendChild(badge);}
    sq.onmousedown=(e)=>{
      if(e.button===2){rDragFrom=alg;return;}
      userArrows=[];engineArrows=[];rightMarks.clear();renderArrows();
      if(engineThinking||isEngineTurn(entry.fen))return;
      if(selected&&legalDots.has(alg)){const uci=selected+alg;selected=null;legalDots.clear();playMove(uci);return;}
      if(piece){dragState={from:alg,piece,startX:e.clientX,startY:e.clientY,moved:false};selected=alg;loadDots(entry.fen,alg);}
      else{selected=null;legalDots.clear();renderBoard();}
    };
    sq.onmouseup=(e)=>{
      if(e.button===2&&rDragFrom){
        const to=alg;
        if(to===rDragFrom)rightMarks.has(to)?rightMarks.delete(to):rightMarks.add(to);
        else{
          let color='rgba(129,182,76,.92)';
          if(e.shiftKey)color='rgba(235,97,80,.92)'; else if(e.altKey)color='rgba(92,139,176,.95)'; else if(e.ctrlKey)color='rgba(247,198,49,.95)';
          const idx=userArrows.findIndex(x=>x.from===rDragFrom&&x.to===to);
          if(idx>=0)userArrows.splice(idx,1); else userArrows.push({from:rDragFrom,to,color,opacity:.9});
        }
        rDragFrom=null;renderBoard();
      }
    };
    el.appendChild(sq);
  }
  renderArrows(); renderHistory(); syncCoachBanner();
}

window.addEventListener('mousemove',(e)=>{
  if(!dragState)return;
  if(Math.hypot(e.clientX-dragState.startX,e.clientY-dragState.startY)>8)dragState.moved=true;
  const g=document.getElementById('dragGhost');
  if(dragState.moved){g.innerHTML=pieceSvg(dragState.piece);g.style.display='block';g.style.left=e.clientX+'px';g.style.top=e.clientY+'px';renderBoard();}
});
window.addEventListener('mouseup',(e)=>{
  if(!dragState||e.button!==0)return;
  const g=document.getElementById('dragGhost');g.style.display='none';
  const dropSq=sqFromClientXY(e.clientX,e.clientY),st=dragState;dragState=null;
  if(st.moved&&dropSq&&dropSq!==st.from&&legalDots.has(dropSq)){selected=null;legalDots.clear();playMove(st.from+dropSq);}
  else renderBoard();
});

function renderHistory(){
  const el=document.getElementById('history'),live=document.getElementById('liveAnalysis').checked;el.innerHTML='';
  history.forEach((h,i)=>{
    const b=document.createElement('span');b.className='ply'+(i===viewIdx?' active':'');
    b.textContent=i===0?'Start':`${i}. ${h.san||h.uci}${(live&&h.review)?' '+h.review.symbol:''}`;
    b.onclick=()=>jumpToPly(i);el.appendChild(b);
  });
}

function jumpToPly(i){
  if(i<0||i>=history.length)return;
  viewIdx=i;selected=null;legalDots.clear();userArrows=[];engineArrows=[];clearChainOverlay();
  const h=history[i];
  if(h.uci)engineArrows=[{from:h.uci.slice(0,2),to:h.uci.slice(2,4),color:h.review?.color||'rgba(27,172,166,.9)',opacity:.82}];
  analyzeCurrent();
}
function goStart(){jumpToPly(0);}
function goEnd(){jumpToPly(history.length-1);}
function stepPrev(){if(viewIdx>0)jumpToPly(viewIdx-1);}
function stepNext(){if(viewIdx<history.length-1)jumpToPly(viewIdx+1);}

window.addEventListener('keydown',(e)=>{
  if(['INPUT','TEXTAREA','SELECT'].includes(document.activeElement.tagName))return;
  if(e.key==='ArrowLeft'){e.preventDefault();stepPrev();}
  else if(e.key==='ArrowRight'){e.preventDefault();stepNext();}
  else if(e.key==='Home'){e.preventDefault();goStart();}
  else if(e.key==='End'){e.preventDefault();goEnd();}
  else if(e.key.toLowerCase()==='f'){e.preventDefault();flipBoard();}
});

function classifyPurpose(m){
  const txt=(m.ideas||[]).join(' ').toLowerCase();
  if(txt.includes('check')||m.score_cp>600)return {label:'Mate / King Hunt',color:'#fa412d',why:'Creates forcing checks or king-zone pressure.'};
  if(txt.includes('captures')||txt.includes('sacrifice')||m.score_cp>140)return {label:'Gain Advantage',color:'#1baca6',why:'Wins material or converts a tactical imbalance.'};
  if(txt.includes('center')||txt.includes('attack vector'))return {label:'Break Position',color:'#f7c631',why:'Opens lines, challenges central pawns, or pries targets.'};
  return {label:'Develop & Initiative',color:'#81b64c',why:'Improves piece activity and keeps coordination.'};
}

function clearChainOverlay(){chainArrows=[];chainBadges=[];renderArrows();renderBoard();}

async function buildIdeaChain(moveObj){
  if(!moveObj)return;
  const limit=Math.max(1,Math.min(8,parseInt(document.getElementById('chainLimit').value||'4',10)));
  const purpose=classifyPurpose(moveObj);
  chainArrows=[]; chainBadges=[];
  let fen=currentEntry().fen;
  let curUci=moveObj.uci;
  const lines=[];

  for(let step=1;step<=limit;step++){
    const from=curUci.slice(0,2), to=curUci.slice(2,4);
    chainArrows.push({from,to,color:purpose.color,opacity:Math.max(.55,.96-(step-1)*.08)});
    chainBadges.push({sq:to,step,color:purpose.color});
    lines.push(`${step}. ${curUci}`);
    const mv=await (await fetch('/api/move',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({fen,uci:curUci,strength:'intermediate'})})).json();
    if(!mv.ok)break;
    fen=mv.fen;
    const nextAnalysis=await (await fetch('/api/analyze?strength=intermediate&fen='+encodeURIComponent(fen))).json();
    if(!nextAnalysis.length)break;
    const nextTop=nextAnalysis[0];
    // Stop early if the tactical idea already completed (no check/capture/attack vector left)
    const done=(nextTop.ideas||[]).join(' ').toLowerCase();
    if(step>1 && !done.includes('check') && !done.includes('captures') && !(nextTop.attacks&&nextTop.attacks.length))break;
    curUci=nextTop.uci;
  }
  renderArrows(); renderBoard();
  document.getElementById('coachComment').innerHTML=`<strong>${purpose.label} Chain (${lines.join(' → ')}):</strong> ${purpose.why}`;
}

function renderLearnTab(){
  const box=document.getElementById('learnCards');
  if(!lastAnalysis.length){box.innerHTML='<div class="hint">Enable Live Analysis or click a move to load learning ideas.</div>';return;}
  box.innerHTML='';
  lastAnalysis.slice(0,5).forEach(m=>{
    const p=classifyPurpose(m);
    const card=document.createElement('div');card.className='card';card.style.borderLeftColor=p.color;
    card.onclick=()=>buildIdeaChain(m);
    card.innerHTML=`<span class="lesson-tag" style="background:${p.color}">${p.label}</span> <strong>${m.uci}</strong> <span class="hint">(${(m.score_cp/100).toFixed(2)})</span>
      <div class="note">${p.why}</div>
      <div class="note">${(m.ideas||[]).join(' ')}</div>
      <div class="hint">Click to trace chain up to max steps on board.</div>`;
    box.appendChild(card);
  });
}

function uciToSanApprox(fen, uci, allUcis){
  const pieceMap={p:'',n:'N',b:'B',r:'R',q:'Q',k:'K'}, grid=parseBoard(fen);
  const f1=uci.charCodeAt(0)-97, r1=8-parseInt(uci[1],10), f2=uci.charCodeAt(2)-97, r2=8-parseInt(uci[3],10);
  const p=grid[r1][f1]||'P', t=p.toLowerCase();
  if(t==='k'&&Math.abs(f2-f1)===2)return f2>f1?'O-O':'O-O-O';
  const cap=!!grid[r2][f2]||(t==='p'&&f1!==f2);
  let dis='';
  if(t!=='p'){
    const others=allUcis.filter(u=>u!==uci&&u.slice(2,4)===uci.slice(2,4)&&grid[8-parseInt(u[1],10)][u.charCodeAt(0)-97]===p);
    if(others.length){const sf=others.some(u=>u[0]===uci[0]), sr=others.some(u=>u[1]===uci[1]);dis=!sf?uci[0]:(!sr?uci[1]:uci.slice(0,2));}
  }
  return (t==='p'&&cap?uci[0]:pieceMap[t])+dis+(cap?'x':'')+uci.slice(2,4)+(uci[4]?'='+uci[4].toUpperCase():'');
}

async function playMove(uci){
  const fen=currentEntry().fen, allUcis=await (await fetch('/api/legal-all?fen='+encodeURIComponent(fen))).json(), san=uciToSanApprox(fen,uci,allUcis);
  const data=await (await fetch('/api/move',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({fen,uci,strength:getStrength()})})).json();
  if(!data.ok){document.getElementById('coachComment').textContent=data.error||'Illegal move.';return;}
  history=history.slice(0,viewIdx+1);
  history.push({fen:data.fen,uci:data.played.uci,san,review:data.played,best:data.best});
  viewIdx=history.length-1; clearChainOverlay();
  renderBoard();
  await maybeEngineReply();
}

async function maybeEngineReply(){
  const entry=currentEntry();
  if(!isEngineTurn(entry.fen)){await analyzeCurrent();return;}
  engineThinking=true;
  document.getElementById('coachComment').textContent='Engine is calculating...';
  const allUcis=await (await fetch('/api/legal-all?fen='+encodeURIComponent(entry.fen))).json();
  const data=await (await fetch('/api/engine-move',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({fen:entry.fen,strength:getStrength()})})).json();
  engineThinking=false;
  if(!data.ok){document.getElementById('coachComment').textContent=data.error||'Game over.';return;}
  const san=uciToSanApprox(entry.fen,data.played.uci,allUcis);
  history=history.slice(0,viewIdx+1);
  history.push({fen:data.fen,uci:data.played.uci,san,review:data.played,best:data.best});
  viewIdx=history.length-1;
  engineArrows=(data.played.attacks||[]).map(a=>({from:a.from,to:a.to,color:a.kind==='king'?'rgba(235,97,80,.92)':'rgba(27,172,166,.92)',opacity:.85}));
  await analyzeCurrent();
}

async function analyzeCurrent(){
  const entry=currentEntry(), live=document.getElementById('liveAnalysis').checked, evalBar=document.getElementById('evalBar'), box=document.getElementById('moves');
  if(!live){evalBar.classList.add('hidden');document.getElementById('evalText').textContent='OFF';box.innerHTML='<div class="hint" style="padding:12px;text-align:center;">Live analysis is OFF.</div>';renderBoard();return;}
  evalBar.classList.remove('hidden');
  const whiteTurn=entry.fen.split(' ')[1]!=='b';
  const data=await (await fetch('/api/analyze?strength='+encodeURIComponent(getStrength())+'&fen='+encodeURIComponent(entry.fen))).json();
  lastAnalysis=data; box.innerHTML='';
  updatePositionBrief(entry.fen, data);
  if(data.length){
    const whiteCp=whiteTurn?data[0].score_cp:-data[0].score_cp;
    document.getElementById('evalText').textContent=(whiteCp>=0?'+':'')+(whiteCp/100).toFixed(2);
    document.getElementById('evalFill').style.height=Math.max(5,Math.min(95,50+whiteCp/12))+'%';
  }
  renderBoard();
  if(activeTab==='learn')renderLearnTab();
  for(const m of data){
    const card=document.createElement('div');card.className='card';card.style.borderLeftColor=m.color;
    card.onclick=()=>{userArrows=[{from:m.uci.slice(0,2),to:m.uci.slice(2,4),color:'rgba(129,182,76,.94)',opacity:.94}];for(const a of (m.attacks||[]))userArrows.push({from:a.from,to:a.to,color:a.kind==='king'?'rgba(235,97,80,.92)':'rgba(247,198,49,.92)',opacity:.86});renderArrows();};
    const ideas=(m.ideas||[]).map(i=>`<div class="note">+ ${i}</div>`).join('');
    const warns=(m.warnings||[]).map(w=>`<div class="warn">! ${w}</div>`).join('');
    card.innerHTML=`<div class="card-top"><div><strong>${m.uci}</strong><span class="badge" style="background:${m.color}">${m.symbol} ${m.classification}</span></div><span class="hint">${(m.score_cp/100).toFixed(2)} (Δ -${(m.delta_cp/100).toFixed(2)})</span></div><div class="note">${m.comment||''}</div>${ideas}${warns}`;
    box.appendChild(card);
  }
}

function winProb(cp){ return 1 / (1 + Math.exp(-0.00368208 * cp)); }
function estimateGameStats(movesForSide, countsForSide, evalsBefore, evalsAfter){
  if(!movesForSide.length) return {elo:600, accuracy:0, acpl:0};
  let totalLoss=0;
  for(let i=0;i<movesForSide.length;i++){
    const rawDelta=Math.max(0, movesForSide[i].delta_cp || 0);
    totalLoss += Math.min(rawDelta, 600);
    const before=evalsBefore[i] ?? 0, after=evalsAfter[i] ?? 0;
    void(winProb(before) - winProb(after));
  }
  const acpl = totalLoss / movesForSide.length;
  const accuracy = Math.max(5, Math.min(99.5, 103.1668 * Math.exp(-0.04354 * (acpl / 10)) - 3.1669));
  const blunders = countsForSide.Blunder || 0, mistakes = countsForSide.Mistake || 0, inaccuracies = countsForSide.Inaccuracy || 0;
  let elo = 450 + Math.pow(Math.max(0, accuracy - 25) / 75, 1.65) * 2150;
  elo -= blunders * 115 + mistakes * 48 + inaccuracies * 14;
  if((blunders / movesForSide.length) > 0.12) elo -= 140;
  return {elo:Math.round(Math.max(350,Math.min(2850,elo))), accuracy:Number(accuracy.toFixed(1)), acpl:Math.round(acpl)};
}
function parsePgnHeaders(raw){
  const wMatch=raw.match(/\[WhiteElo\s+"(\d+)"\]/i), bMatch=raw.match(/\[BlackElo\s+"(\d+)"\]/i);
  return {White:wMatch?parseInt(wMatch[1],10):null, Black:bMatch?parseInt(bMatch[1],10):null};
}

async function runFullGameReview(){
  switchTab('review');
  const sumEl=document.getElementById('reviewSummary'), keyEl=document.getElementById('reviewKeyMoves'), listEl=document.getElementById('reviewList');
  if(history.length<=1){sumEl.innerHTML='<div class="hint">No moves to review yet.</div>';return;}
  sumEl.innerHTML='<div class="hint">Reviewing all '+(history.length-1)+' moves...</div>';
  keyEl.innerHTML=''; listEl.innerHTML='';
  const counts={White:{},Black:{}}, sideMoves={White:[],Black:[]}, wpBefore={White:[],Black:[]}, wpAfter={White:[],Black:[]};
  for(const c of CATS){counts.White[c]=0;counts.Black[c]=0;}
  for(let i=1;i<history.length;i++){
    const side=(i%2===1)?'White':'Black', beforeFen=history[i-1].fen, uci=history[i].uci;
    if(!history[i].review){
      const r=await (await fetch('/api/move',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({fen:beforeFen,uci,strength:'intermediate'})})).json();
      if(r.ok){history[i].review=r.played;history[i].best=r.best;}
    }
    const rev=history[i].review||{classification:'Good',symbol:'•',color:'#a3b88c',delta_cp:25,score_cp:0,comment:'Solid move.'};
    const bestCp=history[i].best?.score_cp ?? (rev.score_cp + (rev.delta_cp || 0));
    counts[side][rev.classification]=(counts[side][rev.classification]||0)+1;
    sideMoves[side].push(rev); wpBefore[side].push(bestCp); wpAfter[side].push(rev.score_cp ?? 0);
  }
  const statsW=estimateGameStats(sideMoves.White,counts.White,wpBefore.White,wpAfter.White);
  const statsB=estimateGameStats(sideMoves.Black,counts.Black,wpBefore.Black,wpAfter.Black);
  const blundersW=counts.White.Blunder||0, blundersB=counts.Black.Blunder||0;
  const verdict=(blundersW+blundersB===0)?'Crisp, low-blunder battle.':(blundersW+blundersB<=2)?'Competitive game decided by a couple of tactical swings.':'Chaotic tactical slugfest—big turning points in the middlegame.';
  const wActual=pgnElos.White?` · Actual: ${pgnElos.White}`:'', bActual=pgnElos.Black?` · Actual: ${pgnElos.Black}`:'';
  sumEl.innerHTML=`<div><strong>Game Review Summary</strong> — <span class="note">${verdict}</span></div>
    <div class="elo-grid">
      <div class="elo-box"><div class="hint">White Game Rating${wActual}</div><div class="elo-num">${statsW.elo}</div><div class="hint">ACC ${statsW.accuracy}% · ACPL ${statsW.acpl}</div></div>
      <div class="elo-box"><div class="hint">Black Game Rating${bActual}</div><div class="elo-num">${statsB.elo}</div><div class="hint">ACC ${statsB.accuracy}% · ACPL ${statsB.acpl}</div></div>
    </div>
    <table class="stat-table"><thead><tr><th>Classification</th><th>White</th><th>Black</th></tr></thead><tbody>${CATS.map(c=>`<tr><td><span class="badge" style="background:${COLS[c]};margin:0 6px 0 0">${SYMS[c]}</span>${c}</td><td>${counts.White[c]}</td><td>${counts.Black[c]}</td></tr>`).join('')}</tbody></table>`;
  history.forEach((h,i)=>{
    if(i===0||!h.review)return;
    if(["Brilliant","Great","Mistake","Blunder"].includes(h.review.classification)){
      const p=document.createElement('span');p.className='pill';p.style.borderLeft='3px solid '+h.review.color;
      p.textContent=`#${i} ${h.san||h.uci} ${h.review.symbol}`;p.onclick=()=>jumpToPly(i);keyEl.appendChild(p);
    }
    const card=document.createElement('div');card.className='card';card.style.borderLeftColor=h.review.color;card.onclick=()=>jumpToPly(i);
    card.innerHTML=`<div class="card-top"><div><strong>${i}. ${h.san||h.uci}</strong><span class="badge" style="background:${h.review.color}">${h.review.symbol} ${h.review.classification}</span></div><span class="hint">Δ -${h.review.delta_cp} cp</span></div><div class="note">${h.review.comment||''}</div>`;
    listEl.appendChild(card);
  });
  renderHistory(); syncCoachBanner();
}

function showAttackPlan(){
  if(!lastAnalysis.length)return;
  const top=lastAnalysis[0];
  userArrows=[{from:top.uci.slice(0,2),to:top.uci.slice(2,4),color:'rgba(27,172,166,.95)',opacity:.94}];
  for(const a of (top.attacks||[]))userArrows.push({from:a.from,to:a.to,color:a.kind==='king'?'rgba(235,97,80,.95)':'rgba(247,198,49,.95)',opacity:.9});
  renderArrows();
}
function togglePgn(){document.getElementById('pgnBox').classList.toggle('open');}
function exportPgn(){
  const moves=history.slice(1).map((h,i)=>((i%2===0)?(Math.floor(i/2)+1)+'. ':'')+(h.san||h.uci)).join(' ');
  const headers=['[Event "OpenChessEngine Study"]','[Site "Localhost"]',pgnElos.White?`[WhiteElo "${pgnElos.White}"]`:null,pgnElos.Black?`[BlackElo "${pgnElos.Black}"]`:null].filter(Boolean).join('\n');
  const pgn=`${headers}\n\n${moves || '*'}\n`;
  document.getElementById('pgnText').value=pgn;
  const blob=new Blob([pgn],{type:'text/plain'}),url=URL.createObjectURL(blob),a=document.createElement('a');
  a.href=url;a.download='openchessengine-game.pgn';a.click();URL.revokeObjectURL(url);
}
function normalizeSanToken(tok){return tok.replace(/[+#!?]+$/,'').replace(/0-0-0/g,'O-O-O').replace(/0-0/g,'O-O');}
async function loadPgn(){
  const rawPgn=document.getElementById('pgnText').value; pgnElos=parsePgnHeaders(rawPgn);
  const raw=rawPgn.replace(/\[[^\]]*\]/g,' ').replace(/\{[^}]*\}/g,' ').replace(/\d+\.(\.\.)?/g,' ').replace(/\b(1-0|0-1|1\/2-1\/2|\*)\b/g,' ');
  const tokens=raw.trim().split(/\s+/).map(normalizeSanToken).filter(Boolean);
  history=[{fen:START,uci:"",san:"",review:null,best:null}];viewIdx=0;selected=null;clearAllAnnotations();
  for(const tok of tokens){
    const fen=currentEntry().fen, allUcis=await (await fetch('/api/legal-all?fen='+encodeURIComponent(fen))).json();
    let matched=null;
    if(/^[a-h][1-8][a-h][1-8][qrbn]?$/i.test(tok)&&allUcis.includes(tok.toLowerCase()))matched=tok.toLowerCase();
    else for(const u of allUcis)if(normalizeSanToken(uciToSanApprox(fen,u,allUcis))===tok){matched=u;break;}
    if(!matched)break;
    const data=await (await fetch('/api/move',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({fen,uci:matched,strength:'intermediate'})})).json();
    if(!data.ok)break;
    history.push({fen:data.fen,uci:matched,san:tok,review:data.played,best:data.best});
    viewIdx=history.length-1;
  }
  await runFullGameReview(); goStart();
}

function clearAllAnnotations(){userArrows=[];engineArrows=[];chainArrows=[];chainBadges=[];rightMarks.clear();legalDots.clear();renderArrows();renderBoard();}
function onModeChange(){flipped=(getMode()==='black');clearAllAnnotations();if(getMode()==='white'&&viewIdx===0&&currentEntry().fen.split(' ')[1]!=='b')maybeEngineReply();else analyzeCurrent();}
function undoMove(){if(viewIdx>0){viewIdx--;selected=null;clearAllAnnotations();analyzeCurrent();}}
function flipBoard(){flipped=!flipped;renderBoard();}
function loadFen(){const fen=document.getElementById('fenInput').value.trim();if(!fen)return;pgnElos={White:null,Black:null};history=[{fen,uci:'',san:'',review:null,best:null}];viewIdx=0;selected=null;clearAllAnnotations();analyzeCurrent();}
function resetGame(){pgnElos={White:null,Black:null};history=[{fen:START,uci:'',san:'',review:null,best:null}];viewIdx=0;selected=null;clearAllAnnotations();if(getMode()==='white')maybeEngineReply();else analyzeCurrent();}
onThemeChange(); analyzeCurrent();
</script>
</body>
</html>)HTML";

int main() {
    httplib::Server svr;
    svr.Get("/", [](const httplib::Request&, httplib::Response& res) { res.set_content(INDEX_HTML, "text/html; charset=utf-8"); });

    svr.Get("/api/legal", [](const httplib::Request& req, httplib::Response& res) {
        std::string fen = req.has_param("fen") ? req.get_param_value("fen") : "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
        std::string sq = req.has_param("sq") ? req.get_param_value("sq") : "";
        auto targets = oce::legal_targets_from_square(oce::Position::from_fen(fen), sq);
        std::ostringstream oss; oss << "[";
        for (size_t i = 0; i < targets.size(); ++i) { if (i) oss << ","; oss << "\"" << targets[i] << "\""; }
        oss << "]";
        res.set_content(oss.str(), "application/json");
    });

    svr.Get("/api/legal-all", [](const httplib::Request& req, httplib::Response& res) {
        std::string fen = req.has_param("fen") ? req.get_param_value("fen") : "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
        auto ucis = oce::all_legal_moves_uci(oce::Position::from_fen(fen));
        std::ostringstream oss; oss << "[";
        for (size_t i = 0; i < ucis.size(); ++i) { if (i) oss << ","; oss << "\"" << ucis[i] << "\""; }
        oss << "]";
        res.set_content(oss.str(), "application/json");
    });

    svr.Get("/api/analyze", [](const httplib::Request& req, httplib::Response& res) {
        std::string fen = req.has_param("fen") ? req.get_param_value("fen") : "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
        std::string strength = req.has_param("strength") ? req.get_param_value("strength") : "master";
        int depth = oce::strength_to_depth(strength);
        auto ranked = oce::analyze_position(oce::Position::from_fen(fen), depth, 8);
        std::ostringstream oss; oss << "[";
        for (size_t i = 0; i < ranked.size(); ++i) { if (i) oss << ","; oss << ranked_to_json(ranked[i]); }
        oss << "]";
        res.set_content(oss.str(), "application/json");
    });

    svr.Post("/api/move", [](const httplib::Request& req, httplib::Response& res) {
        std::string fen = extract_json_string(req.body, "fen");
        std::string uci = extract_json_string(req.body, "uci");
        std::string strength = extract_json_string(req.body, "strength");
        int depth = oce::strength_to_depth(strength.empty() ? "master" : strength);
        auto r = oce::apply_uci_move(oce::Position::from_fen(fen), uci, depth);
        std::ostringstream oss;
        if (!r.ok) oss << "{\"ok\":false,\"error\":\"" << json_escape(r.error) << "\"}";
        else oss << "{\"ok\":true,\"fen\":\"" << json_escape(r.next_pos.to_fen()) << "\",\"played\":" << ranked_to_json(r.played_review) << ",\"best\":" << ranked_to_json(r.best_alternative) << "}";
        res.set_content(oss.str(), "application/json");
    });

    svr.Post("/api/engine-move", [](const httplib::Request& req, httplib::Response& res) {
        std::string fen = extract_json_string(req.body, "fen");
        std::string strength = extract_json_string(req.body, "strength");
        if (strength.empty()) strength = "master";
        auto pos = oce::Position::from_fen(fen);
        std::string uci = oce::pick_engine_move_for_strength(pos, strength);
        if (uci.empty()) { res.set_content("{\"ok\":false,\"error\":\"No legal moves.\"}", "application/json"); return; }
        auto r = oce::apply_uci_move(pos, uci, oce::strength_to_depth(strength));
        std::ostringstream oss;
        if (!r.ok) oss << "{\"ok\":false,\"error\":\"" << json_escape(r.error) << "\"}";
        else oss << "{\"ok\":true,\"fen\":\"" << json_escape(r.next_pos.to_fen()) << "\",\"played\":" << ranked_to_json(r.played_review) << ",\"best\":" << ranked_to_json(r.best_alternative) << "}";
        res.set_content(oss.str(), "application/json");
    });

    std::cout << "OpenChessEngine GUI running at http://localhost:8080\n";
    svr.listen("127.0.0.1", 8080);
    return 0;
}