#include <gurobi_c++.h>
#include <curl/curl.h>

#include <iostream>
#include <vector>
#include <string>
#include <stdexcept>
#include <utility>
#include <map>
#include <sstream>
#include <ctime>
#include <regex>



struct Cell {
    int value;       // score contribution if enclosed
    bool is_horse;
    bool is_water;
    bool is_portal;
    bool is_grass;   // only grass cells can have walls placed on them
};

// four-connected neighbors
static const int DR[] = {-1, 1, 0, 0};
static const int DC[] = {0, 0, -1, 1};

struct PuzzleInput {
    int rows, cols;
    int budget;
    std::vector<std::vector<Cell>> grid;
    int horse_r, horse_c;
    // might need to change how portals are stored
    std::vector<std::pair<std::pair<int,int>, std::pair<int,int>>> portal_pairs;
};

// read that inline speeds up calculations, we need to flatten the
// grid into a "single line"
inline int idx(int r, int c, int C) { return r * C + c; }

// parse the grid into a PuzzleInput for gurobi
PuzzleInput parse_puzzle(const std::vector<std::string>& raw_grid, int budget) {
    PuzzleInput p;
    p.rows = static_cast<int>(raw_grid.size());
    p.cols = static_cast<int>(raw_grid[0].size());
    p.budget = budget;
    p.horse_r = -1;
    p.horse_c = -1;
    p.grid.resize(p.rows, std::vector<Cell>(p.cols));

    // Map portal character -> list of locations (for pairing by matching digit)
    std::map<char, std::vector<std::pair<int,int>>> portal_map;

    for (int r = 0; r < p.rows; r++) {
        for (int c = 0; c < p.cols; c++) {
            Cell& cell = p.grid[r][c];
            cell.is_horse = false;
            cell.is_water = false;
            cell.is_portal = false;
            cell.is_grass = false;

            char ch = raw_grid[r][c];
            if (ch == 'H') {
                cell.value = 1;
                cell.is_horse = true;
                p.horse_r = r;
                p.horse_c = c;
            // all the scores are different than you'd expect
            } else if (ch == 'C') {
                cell.value = 4;   // cherry is actually counted as 4
            } else if (ch == 'G') {
                cell.value = 11;  // golden apple is actually counted as 11
            } else if (ch == 'S') {
                cell.value = -4;  // bee swarm is actually -4
            } else if (ch == '~') {
                cell.value = 0;
                cell.is_water = true; // water ~
            } else if (ch >= '0' && ch <= '9') {
                cell.value = 1;
                cell.is_portal = true;
                portal_map[ch].push_back({r, c});
            } else {
                cell.value = 1;   // grass ('.')
                cell.is_grass = true;
            }
        }
    }

    if (p.horse_r < 0) {
        throw std::runtime_error("No horse found in grid!");
    }

    // each portal pair is stored in the PuzzleInput's portal_pairs in a vector of pairs of two pairs of ints representing coords
    for (auto& [ch, locs] : portal_map) {
        for (size_t i = 0; i + 1 < locs.size(); i += 2) {
            p.portal_pairs.push_back({locs[i], locs[i + 1]});
        }
    }

    return p;
}

// inline function that checks if a cell is on the boundary
inline bool is_boundary(int r, int c, int R, int C) {
    return r == 0 || r == R - 1 || c == 0 || c == C - 1;
}

// grabs list of neighbors and returns them in a vector of pairs representing coords
std::vector<std::pair<int,int>> get_neighbors(
    int r, int c, int R, int C,
    const std::vector<std::pair<std::pair<int,int>, std::pair<int,int>>>& portal_pairs)
{
    std::vector<std::pair<int,int>> nbrs;

    // 4-connected
    for (int d = 0; d < 4; d++) {
        int nr = r + DR[d];
        int nc = c + DC[d];
        if (nr >= 0 && nr < R && nc >= 0 && nc < C) {
            nbrs.push_back({nr, nc});
        }
    }

    // check the portal pairs to add any adjacent squares from portals
    for (const auto& [a, b] : portal_pairs) {
        if (a.first == r && a.second == c) {
            nbrs.push_back(b);
        } else if (b.first == r && b.second == c) {
            nbrs.push_back(a);
        }
    }

    return nbrs;
}

// build the ILP and then solve
void solve(const PuzzleInput& p) {
    const int R = p.rows;
    const int C = p.cols;
    const int N = R * C;  // total cells (loose flow bound)

    try {
        GRBEnv env(true);
        env.set(GRB_IntParam_LogToConsole, 1);
        env.set(GRB_DoubleParam_TimeLimit, 120.0);
        env.start();

        GRBModel model(env);
        model.set(GRB_StringAttr_ModelName, "enclose_horse");

        // we're mostly using binary variables, and then continuous flow variables
        // to represent reachability from a square to another square

        // w[r][c] = 1 if we place a wall at (r,c)
        std::vector<std::vector<GRBVar>> w(R, std::vector<GRBVar>(C));
        // e[r][c] = 1 if (r,c) is enclosed (no escape path to boundary)
        std::vector<std::vector<GRBVar>> e(R, std::vector<GRBVar>(C));

        // flow variables
        // keyed by directed edge (flat_src, flat_dst).
        std::map<std::pair<int,int>, GRBVar> flow;

        for (int r = 0; r < R; r++) {
            for (int c = 0; c < C; c++) {
                std::string suffix = std::to_string(r) + "_" + std::to_string(c);
                w[r][c] = model.addVar(0, 1, 0, GRB_BINARY, "w_" + suffix);
                e[r][c] = model.addVar(0, 1, 0, GRB_BINARY, "e_" + suffix);
            }
        }

        // add flow variables for every directed edge between non-water cells
        for (int r = 0; r < R; r++) {
            for (int c = 0; c < C; c++) {
                if (p.grid[r][c].is_water) continue;
                int src = idx(r, c, C);
                auto nbrs = get_neighbors(r, c, R, C, p.portal_pairs);
                for (auto [nr, nc] : nbrs) {
                    if (p.grid[nr][nc].is_water) continue;
                    int dst = idx(nr, nc, C);
                    auto key = std::make_pair(src, dst);
                    if (flow.find(key) == flow.end()) {
                        flow[key] = model.addVar(
                            0, N, 0, GRB_CONTINUOUS,
                            "f_" + std::to_string(src) + "_" + std::to_string(dst));
                    }
                }
            }
        }

        // objective is to maximize number of enclosed square
        GRBLinExpr obj = 0;
        for (int r = 0; r < R; r++) {
            for (int c = 0; c < C; c++) {
                if (!p.grid[r][c].is_water) {
                    obj += p.grid[r][c].value * e[r][c];
                }
            }
        }
        model.setObjective(obj, GRB_MAXIMIZE);

        

        // c1 is wall budget, need w[r][c] to be <= budget
        GRBLinExpr wall_count = 0;
        for (int r = 0; r < R; r++)
            for (int c = 0; c < C; c++)
                wall_count += w[r][c];
        model.addConstr(wall_count <= p.budget, "budget");

        // c2 is only grass cells can have walls, water cells can't be enclosed
        for (int r = 0; r < R; r++) {
            for (int c = 0; c < C; c++) {
                if (!p.grid[r][c].is_grass) {
                    model.addConstr(w[r][c] == 0);
                }
                if (p.grid[r][c].is_water) {
                    model.addConstr(e[r][c] == 0);
                }
            }
        }

        // c3 is a cell can't be both a wall and enclosed
        for (int r = 0; r < R; r++)
            for (int c = 0; c < C; c++)
                model.addConstr(w[r][c] + e[r][c] <= 1,
                    "mutex_" + std::to_string(r) + "_" + std::to_string(c));

        // c4 horse MUST be enclosed, can't place a wall on the horse
        model.addConstr(e[p.horse_r][p.horse_c] == 1, "horse_enclosed");
        model.addConstr(w[p.horse_r][p.horse_c] == 0, "horse_not_wall");


        // this is the big one: if a non-water cell is enclosed,
        // all the non-water neighbors either is enclosed or a wall.
        // this yields the equation
        // e[r][c] <= e[neighbor_r][neighbor_c] + w[neighbor_r][neighbor_c]
        

        // also, non-water cells on the boundary can't be enclosed since they
        // can escape off the edge of the grid. don't have to worry about 
        // water cells on the edge since e = 0;

        for (int r = 0; r < R; r++) {
            for (int c = 0; c < C; c++) {
                if (p.grid[r][c].is_water) continue;

                // Boundary grass/item cells can't be enclosed
                if (is_boundary(r, c, R, C)) {
                    model.addConstr(e[r][c] == 0,
                        "boundary_" + std::to_string(r) + "_" + std::to_string(c));
                    continue;
                }

                // For non-boundary cells, check if they have any neighbor
                // that is out-of-bounds (shouldn't happen for interior cells
                // in a rectangle, but be safe).
                auto nbrs = get_neighbors(r, c, R, C, p.portal_pairs);
                for (auto [nr, nc] : nbrs) {
                    if (p.grid[nr][nc].is_water) continue;  // water blocks escape
                    model.addConstr(e[r][c] <= e[nr][nc] + w[nr][nc],
                        "prop_" + std::to_string(r) + "_" + std::to_string(c)
                        + "_" + std::to_string(nr) + "_" + std::to_string(nc));
                }
            }
        }

        // --- C6: Flow-based reachability (horse-connectivity) ---
        //

        // the horse is a source, produces flow. all enclosed cells consume exactly 1
        // unit. this makes sure that all cells are reachable for 
        // The horse is a source producing flow. Every other enclosed
        // cell consumes exactly 1 unit. This ensures all enclosed
        // cells are reachable from the horse through enclosed cells.
        //
        // Flow capacity: flow can only traverse edges where both
        // endpoints are enclosed.
        //
        //   f[src->dst] <= N * e[src_r][src_c]
        //   f[src->dst] <= N * e[dst_r][dst_c]
        //
        // Conservation:
        //   Horse:  flow_out - flow_in = (total_enclosed - 1)
        //   Others: flow_in - flow_out = e[r][c]

        // Flow capacity constraints
        for (auto& [edge, fvar] : flow) {
            int sr = edge.first / C, sc = edge.first % C;
            int dr = edge.second / C, dc = edge.second % C;
            model.addConstr(fvar <= N * e[sr][sc]);
            model.addConstr(fvar <= N * e[dr][dc]);
        }

        // Precompute total enclosed expression (used at horse node)
        GRBLinExpr total_enclosed = 0;
        for (int r = 0; r < R; r++)
            for (int c = 0; c < C; c++)
                if (!p.grid[r][c].is_water)
                    total_enclosed += e[r][c];

        // Flow conservation at each non-water cell
        for (int r = 0; r < R; r++) {
            for (int c = 0; c < C; c++) {
                if (p.grid[r][c].is_water) continue;

                int me = idx(r, c, C);
                GRBLinExpr flow_in = 0;
                GRBLinExpr flow_out = 0;

                auto nbrs = get_neighbors(r, c, R, C, p.portal_pairs);
                for (auto [nr, nc] : nbrs) {
                    if (p.grid[nr][nc].is_water) continue;
                    int them = idx(nr, nc, C);

                    auto in_key = std::make_pair(them, me);
                    auto out_key = std::make_pair(me, them);

                    if (flow.count(in_key))  flow_in  += flow[in_key];
                    if (flow.count(out_key)) flow_out += flow[out_key];
                }

                if (p.grid[r][c].is_horse) {
                    // Source: pushes out enough flow for all other enclosed cells
                    model.addConstr(flow_out - flow_in == total_enclosed - 1,
                        "flow_horse");
                } else {
                    // Sink: absorbs 1 unit if enclosed, 0 if not
                    model.addConstr(flow_in - flow_out == e[r][c],
                        "flow_" + std::to_string(r) + "_" + std::to_string(c));
                }
            }
        }

        
        // Solve
        model.optimize();

        int status = model.get(GRB_IntAttr_Status);
        if (status == GRB_OPTIMAL || status == GRB_SUBOPTIMAL) {
            double obj_val = model.get(GRB_DoubleAttr_ObjVal);
            double gap = model.get(GRB_DoubleAttr_MIPGap);

            // ANSI color codes
            const char* RESET   = "\033[0m";
            const char* BOLD    = "\033[1m";
            const char* DIM     = "\033[2m";
            const char* WHITE   = "\033[1;37m";
            const char* GREEN   = "\033[1;32m";
            const char* YELLOW  = "\033[1;33m";
            const char* RED     = "\033[1;31m";
            const char* CYAN    = "\033[1;36m";
            const char* MAGENTA = "\033[1;35m";
            const char* BLUE    = "\033[1;34m";
            // Background colors for grid cells
            const char* BG_WATER    = "\033[44m";       // blue bg
            const char* BG_WALL     = "\033[47m\033[30m"; // white bg, black text
            const char* BG_ENCLOSED = "\033[42m\033[30m"; // green bg, black text
            const char* BG_HORSE    = "\033[43m\033[30m"; // yellow bg, black text
            const char* BG_CHERRY   = "\033[45m\033[37m"; // magenta bg, white text
            const char* BG_GOLDEN   = "\033[43m\033[30m"; // yellow bg, black text
            const char* BG_BEE      = "\033[41m\033[37m"; // red bg, white text
            const char* BG_PORTAL   = "\033[46m\033[30m"; // cyan bg, black text
            const char* BG_OPEN     = "\033[0m";         // default

            std::cout << "\n";

            // Print solution grid with colored blocks
            std::cout << "  ";
            for (int c = 0; c < C; c++) {
                std::cout << DIM << (c % 5 == 0 ? std::to_string(c) : " ");
                if (c % 5 == 0 && c >= 10) c > 0 ? std::cout << "" : std::cout << " ";
            }
            std::cout << RESET << "\n";

            for (int r = 0; r < R; r++) {
                std::cout << DIM << (r < 10 ? " " : "") << r << RESET << " ";
                for (int c = 0; c < C; c++) {
                    if (p.grid[r][c].is_water) {
                        std::cout << BG_WATER << "  " << RESET;
                    } else if (w[r][c].get(GRB_DoubleAttr_X) > 0.5) {
                        std::cout << BG_WALL << "##" << RESET;
                    } else if (e[r][c].get(GRB_DoubleAttr_X) > 0.5) {
                        if (p.grid[r][c].is_horse)
                            std::cout << BG_HORSE << "HH" << RESET;
                        else if (p.grid[r][c].is_portal)
                            std::cout << BG_PORTAL << " P" << RESET;
                        else if (p.grid[r][c].value == 4)  // cherry
                            std::cout << BG_CHERRY << " C" << RESET;
                        else if (p.grid[r][c].value == 11) // golden apple
                            std::cout << BG_GOLDEN << " G" << RESET;
                        else if (p.grid[r][c].value == -4) // bee swarm
                            std::cout << BG_BEE << " S" << RESET;
                        else
                            std::cout << BG_ENCLOSED << "  " << RESET;
                    } else {
                        // Open cell — show what's there dimly
                        char ch = '.';
                        if (p.grid[r][c].value == 4)  ch = 'C';
                        else if (p.grid[r][c].value == 11) ch = 'G';
                        else if (p.grid[r][c].value == -4) ch = 'S';
                        else if (p.grid[r][c].is_portal) ch = 'P';
                        if (ch == '.')
                            std::cout << DIM << " ." << RESET;
                        else
                            std::cout << DIM << " " << ch << RESET;
                    }
                }
                std::cout << "\n";
            }

            // Legend
            std::cout << "\n  " << BG_ENCLOSED << "  " << RESET << " Enclosed  "
                      << BG_WALL << "##" << RESET << " Wall  "
                      << BG_WATER << "  " << RESET << " Water  "
                      << BG_HORSE << "HH" << RESET << " Horse  "
                      << BG_CHERRY << " C" << RESET << " Cherry  "
                      << BG_GOLDEN << " G" << RESET << " Golden  "
                      << BG_BEE << " S" << RESET << " Bee  "
                      << BG_PORTAL << " P" << RESET << " Portal\n";

            // Stats
            int walls_used = 0;
            int enclosed_count = 0;
            for (int r = 0; r < R; r++) {
                for (int c = 0; c < C; c++) {
                    if (w[r][c].get(GRB_DoubleAttr_X) > 0.5) walls_used++;
                    if (e[r][c].get(GRB_DoubleAttr_X) > 0.5) enclosed_count++;
                }
            }

            std::cout << "\n" << YELLOW << "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━" << RESET << "\n";
            std::cout << "  " << WHITE << "Score: " << GREEN << static_cast<int>(obj_val) << RESET;
            if (gap > 0.0001) {
                std::cout << "  " << DIM << "(gap: " << (gap * 100.0) << "%)" << RESET;
            }
            std::cout << "\n";
            std::cout << "  " << DIM << "Walls used:     " << RESET << walls_used << " / " << p.budget << "\n";
            std::cout << "  " << DIM << "Enclosed cells: " << RESET << enclosed_count << "\n";

            // Wall placements
            std::cout << "  " << DIM << "Wall positions: " << RESET;
            bool first = true;
            for (int r = 0; r < R; r++) {
                for (int c = 0; c < C; c++) {
                    if (w[r][c].get(GRB_DoubleAttr_X) > 0.5) {
                        if (!first) std::cout << ", ";
                        std::cout << "(" << r << "," << c << ")";
                        first = false;
                    }
                }
            }
            std::cout << "\n" << YELLOW << "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━" << RESET << "\n";

        } else if (status == GRB_INFEASIBLE) {
            std::cout << "Model is infeasible.\n";
            model.computeIIS();
            model.write("infeasible.ilp");
            std::cout << "IIS written to infeasible.ilp for debugging.\n";
        } else {
            std::cout << "Optimization ended with status " << status << "\n";
        }

    } catch (GRBException& ex) {
        std::cerr << "Gurobi error " << ex.getErrorCode()
                  << ": " << ex.getMessage() << "\n";
    }
}

// -------------------------------------------------------
// HTTP fetch helpers
// -------------------------------------------------------
static size_t curl_write_cb(void* contents, size_t size, size_t nmemb, void* userp) {
    size_t total = size * nmemb;
    static_cast<std::string*>(userp)->append(static_cast<char*>(contents), total);
    return total;
}

std::string fetch_url(const std::string& url) {
    CURL* curl = curl_easy_init();
    if (!curl) throw std::runtime_error("Failed to init libcurl");

    std::string response;
    curl_easy_setopt(curl, CURLOPT_URL, url.c_str());
    curl_easy_setopt(curl, CURLOPT_WRITEFUNCTION, curl_write_cb);
    curl_easy_setopt(curl, CURLOPT_WRITEDATA, &response);
    curl_easy_setopt(curl, CURLOPT_FOLLOWLOCATION, 1L);
    curl_easy_setopt(curl, CURLOPT_TIMEOUT, 30L);

    CURLcode res = curl_easy_perform(curl);
    long http_code = 0;
    curl_easy_getinfo(curl, CURLINFO_RESPONSE_CODE, &http_code);
    curl_easy_cleanup(curl);

    if (res != CURLE_OK) {
        throw std::runtime_error("curl error: " + std::string(curl_easy_strerror(res)));
    }
    if (http_code != 200) {
        throw std::runtime_error("HTTP " + std::to_string(http_code) + " fetching " + url);
    }

    return response;
}

// -------------------------------------------------------
// Simple JSON value extraction from window.__LEVEL__ blob
// -------------------------------------------------------
static std::string extract_json_string(const std::string& json, const std::string& key) {
    std::string needle = "\"" + key + "\":\"";
    auto pos = json.find(needle);
    if (pos == std::string::npos) throw std::runtime_error("Key not found: " + key);
    pos += needle.size();
    std::string result;
    for (size_t i = pos; i < json.size(); i++) {
        if (json[i] == '"') break;
        if (json[i] == '\\' && i + 1 < json.size()) {
            i++;
            if (json[i] == 'n') result += '\n';
            else if (json[i] == 't') result += '\t';
            else if (json[i] == '\\') result += '\\';
            else if (json[i] == '"') result += '"';
            else result += json[i];
        } else {
            result += json[i];
        }
    }
    return result;
}

static int extract_json_int(const std::string& json, const std::string& key) {
    std::string needle = "\"" + key + "\":";
    auto pos = json.find(needle);
    if (pos == std::string::npos) throw std::runtime_error("Key not found: " + key);
    pos += needle.size();
    std::string num;
    for (size_t i = pos; i < json.size(); i++) {
        if (json[i] >= '0' && json[i] <= '9') num += json[i];
        else if (num.empty() && json[i] == '-') num += json[i];
        else if (!num.empty()) break;
    }
    return std::stoi(num);
}

// -------------------------------------------------------
// Fetch puzzle from enclose.horse
// -------------------------------------------------------
struct FetchedPuzzle {
    std::vector<std::string> grid;
    int budget;
    std::string name;
    std::string date;
};

FetchedPuzzle fetch_puzzle(const std::string& date) {
    std::string url = "https://enclose.horse/play/" + date;
    std::cout << "Fetching puzzle from " << url << " ...\n";

    std::string html = fetch_url(url);

    // Extract the window.__LEVEL__ JSON object
    std::string marker = "window.__LEVEL__";
    auto pos = html.find(marker);
    if (pos == std::string::npos) {
        throw std::runtime_error("Could not find window.__LEVEL__ in page");
    }

    // Find the JSON object boundaries
    auto brace_start = html.find('{', pos);
    if (brace_start == std::string::npos) {
        throw std::runtime_error("Could not find JSON start");
    }

    // Find matching closing brace
    int depth = 0;
    size_t brace_end = brace_start;
    for (size_t i = brace_start; i < html.size(); i++) {
        if (html[i] == '{') depth++;
        else if (html[i] == '}') {
            depth--;
            if (depth == 0) { brace_end = i; break; }
        }
    }

    std::string json = html.substr(brace_start, brace_end - brace_start + 1);

    FetchedPuzzle fp;
    std::string map_str = extract_json_string(json, "map");
    fp.budget = extract_json_int(json, "budget");
    fp.date = date;

    // Try to extract optional fields
    try { fp.name = extract_json_string(json, "name"); } catch (...) { fp.name = "Unknown"; }

    // Split map string by newlines into grid rows
    std::istringstream ss(map_str);
    std::string line;
    while (std::getline(ss, line)) {
        if (!line.empty()) fp.grid.push_back(line);
    }

    return fp;
}

// grab today's date as yyyy-mm-dd
std::string today_date() {
    time_t now = time(nullptr);
    struct tm* tm_info = localtime(&now);
    char buf[11];
    strftime(buf, sizeof(buf), "%Y-%m-%d", tm_info);
    return std::string(buf);
}


int main(int argc, char* argv[]) {
    // either use date from argv or default to today's date
    std::string date = (argc > 1) ? argv[1] : today_date();

    FetchedPuzzle fp = fetch_puzzle(date);

    std::cout << "\033[1;33m" << "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━" << "\033[0m\n";
    std::cout << "\033[1;37m  " << fp.name << "\033[0m"
              << "  \033[2m(" << fp.date << ")\033[0m\n";
    std::cout << "\033[1;33m" << "━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━━" << "\033[0m\n";

    PuzzleInput puzzle = parse_puzzle(fp.grid, fp.budget);

    
    std::cout << "\033[2m  Grid:         \033[0m" << puzzle.rows << " x " << puzzle.cols << "\n";
    std::cout << "\033[2m  Horse at:     \033[0m(" << puzzle.horse_r << ", " << puzzle.horse_c << ")\n";
    std::cout << "\033[2m  Wall budget:  \033[0m" << puzzle.budget << "\n";
    std::cout << "\033[2m  Portal pairs: \033[0m" << puzzle.portal_pairs.size() << "\n\n";

    solve(puzzle);

    return 0;
}