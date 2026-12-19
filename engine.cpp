#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <iostream>
#include <random>
#include <sstream>
#include <string>
#include <vector>

namespace oce {

enum Piece : int {
    EMPTY = 0,
    WP = 1, WN = 2, WB = 3, WR = 4, WQ = 5, WK = 6,
    BP = -1, BN = -2, BB = -3, BR = -4, BQ = -5, BK = -6
};

struct Move {
    int from = 0;
    int to = 0;
    char promo = 0;
};

struct AttackArrow {
    std::string from;
    std::string to;
    std::string kind; // "king", "hanging", "plan"
    std::string note;
};

struct EvalBreakdown {
    int material = 0;
    int pst = 0;
    int center = 0;
    int development = 0;
    int total() const { return material + pst + center + development; }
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

namespace {

enum TTFlag : uint8_t { TT_NONE = 0, TT_EXACT = 1, TT_ALPHA = 2, TT_BETA = 3 };
struct TTEntry {
    uint64_t key = 0;
    int depth = -1;
    int score = 0;
    TTFlag flag = TT_NONE;
    Move best{};
};

constexpr size_t TT_SIZE = 1 << 19; // 524k entries
std::array<TTEntry, TT_SIZE> g_tt{};
std::array<std::array<Move, 2>, 64> g_killers{};
uint64_t g_zobrist_piece[13][64]{};
uint64_t g_zobrist_side = 0;
bool g_zobrist_init = false;

uint64_t splitmix64(uint64_t& x) {
    x += 0x9e3779b97f4a7c15ULL;
    uint64_t z = x;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ULL;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebULL;
    return z ^ (z >> 31);
}

void init_zobrist() {
    if (g_zobrist_init) return;
    uint64_t seed = 0xC0FFEE2026ULL;
    for (int p = 0; p < 13; ++p)
        for (int sq = 0; sq < 64; ++sq)
            g_zobrist_piece[p][sq] = splitmix64(seed);
    g_zobrist_side = splitmix64(seed);
    g_zobrist_init = true;
}

uint64_t compute_hash(const Position& pos) {
    init_zobrist();
    uint64_t h = 0;
    for (int sq = 0; sq < 64; ++sq) {
        int p = pos.board[sq];
        if (p != EMPTY) h ^= g_zobrist_piece[p + 6][sq];
    }
    if (!pos.white_to_move) h ^= g_zobrist_side;
    return h;
}

constexpr int PAWN_PST[64] = {
     0,  0,  0,  0,  0,  0,  0,  0,
     5, 10, 10,-20,-20, 10, 10,  5,
     5, -5,-10,  0,  0,-10, -5,  5,
     0,  0,  0, 22, 22,  0,  0,  0,
     5,  5, 12, 28, 28, 12,  5,  5,
    12, 12, 20, 32, 32, 20, 12, 12,
    50, 50, 50, 50, 50, 50, 50, 50,
     0,  0,  0,  0,  0,  0,  0,  0
};

constexpr int KNIGHT_PST[64] = {
    -50,-40,-30,-30,-30,-30,-40,-50,
    -40,-20,  0,  5,  5,  0,-20,-40,
    -30,  5, 12, 18, 18, 12,  5,-30,
    -30,  0, 18, 24, 24, 18,  0,-30,
    -30,  5, 18, 24, 24, 18,  5,-30,
    -30,  0, 12, 18, 18, 12,  0,-30,
    -40,-20,  0,  0,  0,  0,-20,-40,
    -50,-40,-30,-30,-30,-30,-40,-50
};

constexpr int KING_MG_PST[64] = {
    20, 30, 10,  0,  0, 10, 30, 20,
    20, 20,  0,  0,  0,  0, 20, 20,
   -10,-20,-20,-20,-20,-20,-20,-10,
   -20,-30,-30,-40,-40,-30,-30,-20,
   -30,-40,-40,-50,-50,-40,-40,-30,
   -30,-40,-40,-50,-50,-40,-40,-30,
   -30,-40,-40,-50,-50,-40,-40,-30,
   -30,-40,-40,-50,-50,-40,-40,-30
};

} // namespace

int piece_value(int p) {
    switch (std::abs(p)) {
        case 1: return 100;
        case 2: return 320;
        case 3: return 335;
        case 4: return 500;
        case 5: return 920;
        default: return 0;
    }
}

std::string sq_to_alg(int sq) {
    return {static_cast<char>('a' + (sq % 8)), static_cast<char>('1' + (sq / 8))};
}

int alg_to_sq(const std::string& s) {
    if (s.size() < 2) return -1;
    int f = s[0] - 'a', r = s[1] - '1';
    if (f < 0 || f > 7 || r < 0 || r > 7) return -1;
    return r * 8 + f;
}

bool is_center(int sq) {
    int f = sq % 8, r = sq / 8;
    return (f == 3 || f == 4) && (r == 3 || r == 4);
}

int strength_to_depth(const std::string& strength) {
    if (strength == "club") return 1;
    if (strength == "intermediate") return 2;
    if (strength == "master") return 3;
    if (strength == "grandmaster") return 4;
    if (strength == "max") return 5;
    return 3;
}

Position Position::from_fen(const std::string& fen) {
    Position pos{};
    std::istringstream iss(fen);
    std::string board_part, turn = "w", castling = "-", ep = "-";
    int halfmove = 0, fullmove = 1;
    iss >> board_part >> turn >> castling >> ep >> halfmove >> fullmove;

    int rank = 7, file = 0;
    for (char c : board_part) {
        if (c == '/') { --rank; file = 0; continue; }
        if (c >= '1' && c <= '8') { file += (c - '0'); continue; }
        int p = EMPTY;
        switch (c) {
            case 'P': p = WP; break; case 'N': p = WN; break; case 'B': p = WB; break;
            case 'R': p = WR; break; case 'Q': p = WQ; break; case 'K': p = WK; break;
            case 'p': p = BP; break; case 'n': p = BN; break; case 'b': p = BB; break;
            case 'r': p = BR; break; case 'q': p = BQ; break; case 'k': p = BK; break;
        }
        if (rank >= 0 && rank < 8 && file >= 0 && file < 8) pos.board[rank * 8 + file] = p;
        ++file;
    }
    pos.white_to_move = (turn != "b");
    pos.castling = castling;
    pos.ep = ep;
    pos.halfmove = std::max(0, halfmove);
    pos.fullmove = std::max(1, fullmove);
    return pos;
}

std::string Position::to_fen() const {
    std::string out;
    for (int r = 7; r >= 0; --r) {
        int empty = 0;
        for (int f = 0; f < 8; ++f) {
            int p = board[r * 8 + f];
            if (p == EMPTY) { ++empty; continue; }
            if (empty) { out += char('0' + empty); empty = 0; }
            char c = ' ';
            switch (p) {
                case WP: c = 'P'; break; case WN: c = 'N'; break; case WB: c = 'B'; break;
                case WR: c = 'R'; break; case WQ: c = 'Q'; break; case WK: c = 'K'; break;
                case BP: c = 'p'; break; case BN: c = 'n'; break; case BB: c = 'b'; break;
                case BR: c = 'r'; break; case BQ: c = 'q'; break; case BK: c = 'k'; break;
            }
            out += c;
        }
        if (empty) out += char('0' + empty);
        if (r > 0) out += '/';
    }
    out += white_to_move ? " w " : " b ";
    out += castling.empty() ? "-" : castling;
    out += " " + (ep.empty() ? std::string("-") : ep);
    out += " " + std::to_string(halfmove) + " " + std::to_string(fullmove);
    return out;
}

bool is_square_attacked(const Position& pos, int target, bool by_white) {
    int tf = target % 8, tr = target / 8;
    int side = by_white ? 1 : -1;

    int pr = tr - side;
    if (pr >= 0 && pr < 8) {
        if (tf > 0 && pos.board[pr * 8 + (tf - 1)] == side * 1) return true;
        if (tf < 7 && pos.board[pr * 8 + (tf + 1)] == side * 1) return true;
    }

    static const int ndf[8] = {1,2,2,1,-1,-2,-2,-1};
    static const int ndr[8] = {2,1,-1,-2,-2,-1,1,2};
    for (int i = 0; i < 8; ++i) {
        int nf = tf + ndf[i], nr = tr + ndr[i];
        if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8 && pos.board[nr * 8 + nf] == side * 2) return true;
    }

    for (int df = -1; df <= 1; ++df)
        for (int dr = -1; dr <= 1; ++dr)
            if (df || dr) {
                int nf = tf + df, nr = tr + dr;
                if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8 && pos.board[nr * 8 + nf] == side * 6) return true;
            }

    static const int ddf[8] = {1,-1,0,0,1,1,-1,-1};
    static const int ddr[8] = {0,0,1,-1,1,-1,1,-1};
    for (int i = 0; i < 8; ++i) {
        for (int s = 1; s < 8; ++s) {
            int nf = tf + ddf[i] * s, nr = tr + ddr[i] * s;
            if (nf < 0 || nf > 7 || nr < 0 || nr > 7) break;
            int p = pos.board[nr * 8 + nf];
            if (p == EMPTY) continue;
            if (p * side > 0) {
                int t = std::abs(p);
                if (i < 4 && (t == 4 || t == 5)) return true;
                if (i >= 4 && (t == 3 || t == 5)) return true;
            }
            break;
        }
    }
    return false;
}

int find_king(const Position& pos, bool white) {
    int k = white ? WK : BK;
    for (int sq = 0; sq < 64; ++sq) if (pos.board[sq] == k) return sq;
    return -1;
}

Position apply_move_raw(Position pos, const Move& m) {
    int p = pos.board[m.from];
    int captured = pos.board[m.to];
    pos.board[m.from] = EMPTY;

    if (std::abs(p) == 1 && m.to == alg_to_sq(pos.ep) && captured == EMPTY) {
        int cap_sq = pos.white_to_move ? (m.to - 8) : (m.to + 8);
        if (cap_sq >= 0 && cap_sq < 64) pos.board[cap_sq] = EMPTY;
    }
    if (std::abs(p) == 6 && std::abs((m.to % 8) - (m.from % 8)) == 2) {
        int rank = m.from / 8;
        if (m.to % 8 == 6) { pos.board[rank * 8 + 5] = pos.board[rank * 8 + 7]; pos.board[rank * 8 + 7] = EMPTY; }
        else if (m.to % 8 == 2) { pos.board[rank * 8 + 3] = pos.board[rank * 8 + 0]; pos.board[rank * 8 + 0] = EMPTY; }
    }
    pos.ep = (std::abs(p) == 1 && std::abs((m.to / 8) - (m.from / 8)) == 2) ? sq_to_alg((m.from + m.to) / 2) : "-";

    auto drop_right = [&](char ch) {
        pos.castling.erase(std::remove(pos.castling.begin(), pos.castling.end(), ch), pos.castling.end());
    };
    if (p == WK) { drop_right('K'); drop_right('Q'); }
    if (p == BK) { drop_right('k'); drop_right('q'); }
    if (m.from == 0 || m.to == 0) drop_right('Q');
    if (m.from == 7 || m.to == 7) drop_right('K');
    if (m.from == 56 || m.to == 56) drop_right('q');
    if (m.from == 63 || m.to == 63) drop_right('k');
    if (pos.castling.empty()) pos.castling = "-";

    if (m.promo && std::abs(p) == 1) {
        int promo_t = (m.promo == 'r') ? 4 : (m.promo == 'b') ? 3 : (m.promo == 'n') ? 2 : 5;
        pos.board[m.to] = (p > 0 ? 1 : -1) * promo_t;
    } else {
        pos.board[m.to] = p;
    }
    pos.halfmove = (std::abs(p) == 1 || captured != EMPTY) ? 0 : pos.halfmove + 1;
    if (!pos.white_to_move) ++pos.fullmove;
    pos.white_to_move = !pos.white_to_move;
    return pos;
}

std::vector<Move> generate_legal_moves(const Position& pos, bool captures_only = false) {
    std::vector<Move> pseudo, legal;
    int side = pos.white_to_move ? 1 : -1;

    for (int sq = 0; sq < 64; ++sq) {
        int p = pos.board[sq];
        if (p * side <= 0) continue;
        int f = sq % 8, r = sq / 8, t = std::abs(p);

        if (t == 1) {
            int dir = pos.white_to_move ? 1 : -1;
            int start_r = pos.white_to_move ? 1 : 6;
            int nr = r + dir;
            if (nr >= 0 && nr < 8) {
                int to = nr * 8 + f;
                if (!captures_only && pos.board[to] == EMPTY) {
                    if (nr == 7 || nr == 0) for (char pr : {'q', 'r', 'b', 'n'}) pseudo.push_back({sq, to, pr});
                    else pseudo.push_back({sq, to, 0});
                    if (r == start_r) {
                        int to2 = (r + 2 * dir) * 8 + f;
                        if (pos.board[to2] == EMPTY) pseudo.push_back({sq, to2, 0});
                    }
                }
                for (int df : {-1, 1}) {
                    int nf = f + df;
                    if (nf >= 0 && nf < 8) {
                        int cto = nr * 8 + nf;
                        bool is_ep = (sq_to_alg(cto) == pos.ep);
                        if (pos.board[cto] * side < 0 || is_ep) {
                            if (nr == 7 || nr == 0) for (char pr : {'q', 'r', 'b', 'n'}) pseudo.push_back({sq, cto, pr});
                            else pseudo.push_back({sq, cto, 0});
                        }
                    }
                }
            }
        } else if (t == 2) {
            static const int df[8] = {1,2,2,1,-1,-2,-2,-1};
            static const int dr[8] = {2,1,-1,-2,-2,-1,1,2};
            for (int i = 0; i < 8; ++i) {
                int nf = f + df[i], nr = r + dr[i];
                if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8) {
                    int to = nr * 8 + nf;
                    int dst = pos.board[to] * side;
                    if (dst < 0 || (!captures_only && dst == 0)) pseudo.push_back({sq, to, 0});
                }
            }
        } else if (t == 6) {
            for (int df = -1; df <= 1; ++df)
                for (int dr = -1; dr <= 1; ++dr)
                    if (df || dr) {
                        int nf = f + df, nr = r + dr;
                        if (nf >= 0 && nf < 8 && nr >= 0 && nr < 8) {
                            int to = nr * 8 + nf;
                            int dst = pos.board[to] * side;
                            if (dst < 0 || (!captures_only && dst == 0)) pseudo.push_back({sq, to, 0});
                        }
                    }
            if (!captures_only) {
                int base_r = pos.white_to_move ? 0 : 7;
                if (sq == base_r * 8 + 4 && !is_square_attacked(pos, sq, !pos.white_to_move)) {
                    char k_ch = pos.white_to_move ? 'K' : 'k';
                    char q_ch = pos.white_to_move ? 'Q' : 'q';
                    if (pos.castling.find(k_ch) != std::string::npos &&
                        pos.board[base_r * 8 + 5] == EMPTY && pos.board[base_r * 8 + 6] == EMPTY &&
                        !is_square_attacked(pos, base_r * 8 + 5, !pos.white_to_move) &&
                        !is_square_attacked(pos, base_r * 8 + 6, !pos.white_to_move))
                        pseudo.push_back({sq, base_r * 8 + 6, 0});
                    if (pos.castling.find(q_ch) != std::string::npos &&
                        pos.board[base_r * 8 + 1] == EMPTY && pos.board[base_r * 8 + 2] == EMPTY && pos.board[base_r * 8 + 3] == EMPTY &&
                        !is_square_attacked(pos, base_r * 8 + 2, !pos.white_to_move) &&
                        !is_square_attacked(pos, base_r * 8 + 3, !pos.white_to_move))
                        pseudo.push_back({sq, base_r * 8 + 2, 0});
                }
            }
        } else {
            static const int ddf[8] = {1,-1,0,0,1,1,-1,-1};
            static const int ddr[8] = {0,0,1,-1,1,-1,1,-1};
            int start_i = (t == 3) ? 4 : 0;
            int end_i   = (t == 4) ? 4 : 8;
            for (int i = start_i; i < end_i; ++i) {
                for (int s = 1; s < 8; ++s) {
                    int nf = f + ddf[i] * s, nr = r + ddr[i] * s;
                    if (nf < 0 || nf > 7 || nr < 0 || nr > 7) break;
                    int to = nr * 8 + nf;
                    if (pos.board[to] == EMPTY) {
                        if (!captures_only) pseudo.push_back({sq, to, 0});
                    } else {
                        if (pos.board[to] * side < 0) pseudo.push_back({sq, to, 0});
                        break;
                    }
                }
            }
        }
    }

    for (const auto& m : pseudo) {
        Position next = apply_move_raw(pos, m);
        int ksq = find_king(next, pos.white_to_move);
        if (ksq != -1 && !is_square_attacked(next, ksq, !pos.white_to_move)) legal.push_back(m);
    }
    return legal;
}

EvalBreakdown evaluate(const Position& pos) {
    EvalBreakdown b{};
    for (int sq = 0; sq < 64; ++sq) {
        int p = pos.board[sq];
        if (p == EMPTY) continue;
        int sign = (p > 0) ? 1 : -1;
        int t = std::abs(p);
        int mirror = (p > 0) ? sq : ((7 - sq / 8) * 8 + (sq % 8));

        b.material += sign * piece_value(p);
        if (is_center(sq)) b.center += sign * 18;
        if (t == 1) b.pst += sign * PAWN_PST[mirror];
        else if (t == 2) b.pst += sign * KNIGHT_PST[mirror];
        else if (t == 6) b.pst += sign * KING_MG_PST[mirror];
        if ((t == 2 || t == 3) && ((p > 0 && sq / 8 > 0) || (p < 0 && sq / 8 < 7)))
            b.development += sign * 16;
    }
    return b;
}

int move_order_score(const Position& pos, const Move& m, const Move& tt_move, int ply) {
    if (m.from == tt_move.from && m.to == tt_move.to && m.promo == tt_move.promo) return 1000000;
    int vic = std::abs(pos.board[m.to]);
    int att = std::abs(pos.board[m.from]);
    if (vic > 0) return 500000 + vic * 100 - att;
    if (m.promo) return 400000;
    if (ply < 64) {
        if (g_killers[ply][0].from == m.from && g_killers[ply][0].to == m.to) return 200000;
        if (g_killers[ply][1].from == m.from && g_killers[ply][1].to == m.to) return 150000;
    }
    return is_center(m.to) ? 50 : 0;
}

int quiescence(const Position& pos, int alpha, int beta, int qdepth) {
    int stand = evaluate(pos).total();
    int side_stand = pos.white_to_move ? stand : -stand;
    if (qdepth <= 0) return side_stand;
    if (side_stand >= beta) return beta;
    if (side_stand > alpha) alpha = side_stand;

    auto caps = generate_legal_moves(pos, true);
    std::sort(caps.begin(), caps.end(), [&](const Move& a, const Move& b) {
        return move_order_score(pos, a, Move{}, 64) > move_order_score(pos, b, Move{}, 64);
    });
    for (const auto& m : caps) {
        int score = -quiescence(apply_move_raw(pos, m), -beta, -alpha, qdepth - 1);
        if (score >= beta) return beta;
        if (score > alpha) alpha = score;
    }
    return alpha;
}

int alphabeta(const Position& pos, int depth, int alpha, int beta, int ply) {
    if (depth <= 0) return quiescence(pos, alpha, beta, 8);

    uint64_t key = compute_hash(pos);
    TTEntry& tte = g_tt[key & (TT_SIZE - 1)];
    Move tt_move{};
    if (tte.key == key && tte.depth >= depth) {
        if (tte.flag == TT_EXACT) return tte.score;
        if (tte.flag == TT_ALPHA && tte.score <= alpha) return alpha;
        if (tte.flag == TT_BETA && tte.score >= beta) return beta;
        tt_move = tte.best;
    } else if (tte.key == key) {
        tt_move = tte.best;
    }

    auto moves = generate_legal_moves(pos, false);
    if (moves.empty()) {
        int ksq = find_king(pos, pos.white_to_move);
        if (ksq != -1 && is_square_attacked(pos, ksq, !pos.white_to_move)) return -90000 - depth;
        return 0;
    }

    std::sort(moves.begin(), moves.end(), [&](const Move& a, const Move& b) {
        return move_order_score(pos, a, tt_move, ply) > move_order_score(pos, b, tt_move, ply);
    });

    int orig_alpha = alpha, best = -1000000;
    Move best_m = moves.front();

    for (const auto& m : moves) {
        int score = -alphabeta(apply_move_raw(pos, m), depth - 1, -beta, -alpha, ply + 1);
        if (score > best) { best = score; best_m = m; }
        if (best > alpha) alpha = best;
        if (alpha >= beta) {
            if (pos.board[m.to] == EMPTY && ply < 64) {
                g_killers[ply][1] = g_killers[ply][0];
                g_killers[ply][0] = m;
            }
            break;
        }
    }

    tte.key = key; tte.depth = depth; tte.score = best; tte.best = best_m;
    tte.flag = (best <= orig_alpha) ? TT_ALPHA : (best >= beta) ? TT_BETA : TT_EXACT;
    return best;
}

std::vector<AttackArrow> compute_attack_plan(const Position& after, bool attacker_is_white) {
    std::vector<AttackArrow> plan;
    int opp_king = find_king(after, !attacker_is_white);
    std::string k_alg = (opp_king != -1) ? sq_to_alg(opp_king) : "";

    for (int sq = 0; sq < 64; ++sq) {
        int p = after.board[sq];
        if (p == EMPTY) continue;
        bool is_mine = (p > 0) == attacker_is_white;
        if (!is_mine) {
            int val = piece_value(p);
            bool attacked = is_square_attacked(after, sq, attacker_is_white);
            bool defended = is_square_attacked(after, sq, !attacker_is_white);
            if (attacked && !defended && val >= 100) {
                // Find an attacking piece
                for (int a = 0; a < 64; ++a) {
                    int ap = after.board[a];
                    if (ap != EMPTY && (ap > 0) == attacker_is_white) {
                        Position test = after;
                        test.white_to_move = attacker_is_white;
                        for (const auto& m : generate_legal_moves(test, false)) {
                            if (m.from == a && m.to == sq) {
                                plan.push_back({sq_to_alg(a), sq_to_alg(sq), "hanging", "Targets undefended piece"});
                                break;
                            }
                        }
                        if (!plan.empty() && plan.back().to == sq_to_alg(sq)) break;
                    }
                }
            }
        }
    }

    if (!k_alg.empty()) {
        Position test = after;
        test.white_to_move = attacker_is_white;
        for (const auto& m : generate_legal_moves(test, false)) {
            Position nxt = apply_move_raw(test, m);
            int ek = find_king(nxt, !attacker_is_white);
            if (ek != -1 && is_square_attacked(nxt, ek, attacker_is_white)) {
                plan.push_back({sq_to_alg(m.from), k_alg, "king", "Direct king-hunt / check threat"});
                break;
            }
        }
    }
    if (plan.size() > 4) plan.resize(4);
    return plan;
}

void assign_classification(RankedMove& rm, int rank_idx, int gap_to_second_cp, bool is_sac, bool is_forcing) {
    if (rank_idx == 0 && is_sac && gap_to_second_cp >= 80) {
        rm.classification = "Brilliant"; rm.symbol = "!!"; rm.color = "#1baca6";
    } else if (rank_idx == 0 && gap_to_second_cp >= 120) {
        rm.classification = "Great"; rm.symbol = "!"; rm.color = "#5c8bb0";
    } else if (rm.delta_cp <= 5) {
        rm.classification = "Best"; rm.symbol = "★"; rm.color = "#81b64c";
    } else if (rm.delta_cp <= 20) {
        rm.classification = "Excellent"; rm.symbol = "✓"; rm.color = "#96bc4b";
    } else if (rm.delta_cp <= 45) {
        rm.classification = "Good"; rm.symbol = "•"; rm.color = "#a3b88c";
    } else if (is_forcing && rm.delta_cp <= 85) {
        rm.classification = "Interesting"; rm.symbol = "!?"; rm.color = "#7c9ab6";
    } else if (rm.delta_cp <= 105) {
        rm.classification = "Inaccuracy"; rm.symbol = "?!"; rm.color = "#f7c631";
    } else if (rm.delta_cp <= 220) {
        rm.classification = "Mistake"; rm.symbol = "?"; rm.color = "#ffa459";
    } else {
        rm.classification = "Blunder"; rm.symbol = "??"; rm.color = "#fa412d";
    }
}

std::string move_to_uci(const Move& m) {
    return sq_to_alg(m.from) + sq_to_alg(m.to) + (m.promo ? std::string(1, m.promo) : "");
}

std::vector<RankedMove> analyze_position(const Position& pos, int depth, int top_n) {
    auto moves = generate_legal_moves(pos, false);
    std::vector<RankedMove> out;
    out.reserve(moves.size());
    EvalBreakdown before_ev = evaluate(pos);

    int max_d = std::max(1, depth);
    for (const auto& m : moves) {
        Position next = apply_move_raw(pos, m);
        int score = 0;
        for (int d = 1; d <= max_d; ++d) {
            score = -alphabeta(next, d - 1, -1000000, 1000000, 1);
        }

        RankedMove rm;
        rm.uci = move_to_uci(m);
        rm.score_cp = score;
        rm.attacks = compute_attack_plan(next, pos.white_to_move);

        int moved = std::abs(pos.board[m.from]);
        int captured = std::abs(pos.board[m.to]);
        int ksq_opp = find_king(next, !pos.white_to_move);
        bool gives_check = (ksq_opp != -1 && is_square_attacked(next, ksq_opp, pos.white_to_move));
        bool lands_attacked = is_square_attacked(next, m.to, !pos.white_to_move);
        bool is_sac = lands_attacked && moved > captured && moved >= 2;

        if (captured > 0) rm.ideas.push_back("Captures material (+" + std::to_string(piece_value(captured)) + " cp).");
        if (gives_check) rm.ideas.push_back("Delivers check and forces a response.");
        if (is_center(m.to)) rm.ideas.push_back("Claims or contests the center.");
        EvalBreakdown after_ev = evaluate(next);
        int dev_gain = (after_ev.development - before_ev.development) * (pos.white_to_move ? 1 : -1);
        if (dev_gain > 0) rm.ideas.push_back("Develops a minor piece.");
        if (is_sac && score >= 50) rm.ideas.push_back("Tactical sacrifice—keeps the initiative.");
        if (!rm.attacks.empty()) rm.ideas.push_back("Attack vector: " + rm.attacks.front().from + " -> " + rm.attacks.front().to + " (" + rm.attacks.front().note + ").");
        if (is_sac && score < 0) rm.warnings.push_back("Leaves the piece en prise without compensation.");
        if (moved == 5 && pos.fullmove < 8) rm.warnings.push_back("Early queen move—watch for enemy tempo attacks.");
        if (rm.ideas.empty() && rm.warnings.empty()) rm.ideas.push_back("Solid positional/waiting move.");

        out.push_back(std::move(rm));
    }

    std::sort(out.begin(), out.end(), [](const RankedMove& a, const RankedMove& b) {
        return a.score_cp > b.score_cp;
    });

    if (!out.empty()) {
        int best_score = out[0].score_cp;
        int gap_to_second = (out.size() > 1) ? (out[0].score_cp - out[1].score_cp) : 0;
        for (size_t i = 0; i < out.size(); ++i) {
            out[i].delta_cp = best_score - out[i].score_cp;
            bool is_sac = !out[i].ideas.empty() && out[i].ideas.back().find("sacrifice") != std::string::npos;
            bool is_forcing = false;
            for (const auto& s : out[i].ideas) {
                if (s.find("check") != std::string::npos || s.find("Captures") != std::string::npos) is_forcing = true;
            }
            assign_classification(out[i], static_cast<int>(i), gap_to_second, is_sac, is_forcing);
            if (i == 0) {
                out[i].comment = "Top engine choice—maximizes initiative and tactical pressure.";
            } else if (out[i].classification == "Blunder") {
                out[i].comment = "Severe drop (" + std::to_string(out[i].delta_cp) + " cp). Look for forcing checks, undefended targets, or king-safety moves.";
            } else if (out[i].classification == "Mistake") {
                out[i].comment = "Gives up notable accuracy (" + std::to_string(out[i].delta_cp) + " cp). A sharper move keeps the initiative.";
            } else if (out[i].classification == "Inaccuracy") {
                out[i].comment = "Slightly passive (" + std::to_string(out[i].delta_cp) + " cp). Contested center/development squares are stronger.";
            } else {
                out[i].comment = "Sound move (" + std::to_string(out[i].delta_cp) + " cp off best) that preserves balance.";
            }
        }
    }

    if (static_cast<int>(out.size()) > top_n) out.resize(top_n);
    return out;
}

MoveResult apply_uci_move(const Position& pos, const std::string& uci, int depth) {
    MoveResult res{};
    auto legal = generate_legal_moves(pos, false);
    const Move* chosen = nullptr;
    for (const auto& m : legal) {
        std::string cand = move_to_uci(m);
        if (cand == uci || (uci.size() == 4 && cand.substr(0, 4) == uci && cand.back() == 'q')) {
            chosen = &m;
            break;
        }
    }
    if (!chosen) { res.error = "Illegal move: " + uci; return res; }

    auto all_ranked = analyze_position(pos, depth, static_cast<int>(legal.size()));
    res.next_pos = apply_move_raw(pos, *chosen);
    res.ok = true;

    std::string chosen_uci = move_to_uci(*chosen);
    if (!all_ranked.empty()) res.best_alternative = all_ranked.front();
    for (const auto& rm : all_ranked) {
        if (rm.uci == chosen_uci) { res.played_review = rm; break; }
    }
    if (res.played_review.uci.empty()) {
        res.played_review.uci = chosen_uci;
        res.played_review.classification = "Good";
        res.played_review.symbol = "•";
        res.played_review.color = "#a3b88c";
        res.played_review.comment = "Legal move played.";
    }
    if (res.played_review.uci != res.best_alternative.uci && res.played_review.delta_cp > 45) {
        res.played_review.comment += " Better was " + res.best_alternative.uci + ".";
    }
    return res;
}

std::string pick_engine_move_for_strength(const Position& pos, const std::string& strength) {
    int depth = strength_to_depth(strength);
    auto ranked = analyze_position(pos, depth, 5);
    if (ranked.empty()) return "";
    if (strength == "club" && ranked.size() > 1) {
        static std::mt19937 rng{42};
        std::uniform_int_distribution<size_t> dist(0, std::min<size_t>(2, ranked.size() - 1));
        return ranked[dist(rng)].uci;
    }
    if (strength == "intermediate" && ranked.size() > 1) {
        static std::mt19937 rng{1337};
        std::uniform_int_distribution<size_t> dist(0, 1);
        return ranked[dist(rng)].uci;
    }
    return ranked.front().uci;
}

std::vector<std::string> legal_targets_from_square(const Position& pos, const std::string& sq_alg) {
    int from = alg_to_sq(sq_alg);
    std::vector<std::string> targets;
    if (from < 0) return targets;
    for (const auto& m : generate_legal_moves(pos, false)) {
        if (m.from == from) {
            std::string to_alg = sq_to_alg(m.to);
            if (std::find(targets.begin(), targets.end(), to_alg) == targets.end()) targets.push_back(to_alg);
        }
    }
    return targets;
}

std::vector<std::string> all_legal_moves_uci(const Position& pos) {
    std::vector<std::string> out;
    for (const auto& m : generate_legal_moves(pos, false)) {
        std::string u = move_to_uci(m);
        if (std::find(out.begin(), out.end(), u) == out.end()) out.push_back(u);
    }
    return out;
}

} // namespace oce

#ifndef ENGINE_AS_LIB
int main() {
    std::string start_fen = "rnbqkbnr/pppppppp/8/8/8/8/PPPPPPPP/RNBQKBNR w KQkq - 0 1";
    std::cout << "OpenChessEngine CLI ready.\n";
    auto ranked = oce::analyze_position(oce::Position::from_fen(start_fen), 3, 5);
    for (const auto& m : ranked) {
        std::cout << "[" << m.symbol << " " << m.classification << "] " << m.uci << " " << m.score_cp << "cp\n";
    }
    return 0;
}
#endif