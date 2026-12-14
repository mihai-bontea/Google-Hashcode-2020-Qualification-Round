#pragma once

#include <array>
#include <chrono>

#define EXPL_SPACE 100
#define MAX_CANDIDATES 15

#include "simulation_state.h"
#include "library_urgency.h"

class decision_tree_solver
{
public:
    explicit decision_tree_solver(const Data& data)
    : data(data)
    , state(data)
    , best_state(data)
    , libs_id_order(data.nr_libraries)
    , best_score_at_depth(data.nr_libraries + 1, 0)
    , start_time(std::chrono::steady_clock::now())
    , is_dead(data.nr_libraries, 0)
    {
        dead_trail.reserve(data.nr_libraries);

        // lib_id_order will initially contain {0, 1, ..., nr_libraries - 1}
        std::generate(libs_id_order.begin(), libs_id_order.end(), [i = 0]() mutable { return i++; });

        // For each library, compute an urgency score
        const auto library_urgency = compute_library_urgency(data);

        // Sort the libraries in descending order based on their urgency score
        std::stable_sort(libs_id_order.begin(), libs_id_order.end(), [&library_urgency](int lhs, int rhs){
            return library_urgency[lhs] > library_urgency[rhs];
        });
    }

    Result get_best_allocation()
    {
        for (int max_discrepancies = 0; !is_timer_expired(); ++max_discrepancies)
            search(0, max_discrepancies);
        return {best_state.total_score, best_state.chosen_libs_in_order, best_state.book_to_libs_scanned};
    }

private:
    const Data& data;
    simulation_state state, best_state;
    std::vector<int> libs_id_order;
    std::vector<long long> best_score_at_depth; // Maybe remove
    std::vector<bool> is_library_worthless;

    Result final_result;
    const std::chrono::steady_clock::time_point start_time;

    // If a library no longer produces a score gain, mark it as dead
    std::vector<char> is_dead;
    std::vector<int> dead_trail;

    // When it goes out of scope, undoes the changes that happened after its initialization
    // (libraries that were marked as 'dead' past this snapshot are restored)
    struct TrailGuard
    {
        std::vector<char>& is_dead;
        std::vector<int>& trail;
        std::size_t mark;

        ~TrailGuard()
        {
            while (trail.size() > mark)
            {
                is_dead[trail.back()] = 0;
                trail.pop_back();
            }
        }
    };

    void search(int depth, int discrepancies_left)
    {
        TrailGuard guard{is_dead, dead_trail, dead_trail.size()};

        std::array<int, MAX_CANDIDATES> candidate_buffer;
        const int count = fill_top_candidates(candidate_buffer);

        for (int rank = 0; rank < count && rank <= discrepancies_left; ++rank)
        {
            if (is_timer_expired()) return;
            const int lib_id = candidate_buffer[rank];

            // Proceed with this library
            const int nr_books_to_pick = get_books_to_pick(lib_id);
            state.pick_books_from_lib_adjusted(lib_id, nr_books_to_pick);

            // Update best state if current state is an improvement
            if (state.total_score > best_state.total_score)
                best_state = state;
            // If current score is 25% worse than the best at this depth, prune the branch
            else if (state.total_score * 4 < best_score_at_depth[depth] * 3)
            {
                state.unscan_library(lib_id);
                continue;
            }

            // Update best score at depth
            best_score_at_depth[depth] = std::max(best_score_at_depth[depth], state.total_score);

            search(depth + 1, discrepancies_left - rank);

            // Undo the addition of this library
            state.unscan_library(lib_id);
        }
    }

    /*
     * Explores first EXPL_SPACE libraries in urgency order that haven't been chosen yet.
     * For each one, computes the actual marginal value given what is already scanned and the days left,
     * divided by the library's signup cost. The top k (MAX_CANDIDATES) libraries are filled in the candidate_buffer.
     * Returns the number of candidates found ([0, MAX_CANDIDATES])
     */
    [[nodiscard]]
    int fill_top_candidates(std::array<int, MAX_CANDIDATES>& candidate_buffer)
    {
        std::array<int, EXPL_SPACE> pool_ids, pool_order;
        std::array<double, EXPL_SPACE> pool_density;

        // 1. Collect the first EXPL_SPACE libraries in urgency order that have positive gain
        int pool_size = 0;
        for (int lib_id : libs_id_order)
        {
            // Already chosen, or already known to be worthless in this subtree
            if (state.books_scanned_from_lib[lib_id] || is_dead[lib_id])
                continue;

            const int nr_books_to_pick = get_books_to_pick(lib_id);
            const long long gain = nr_books_to_pick ? get_raw_score_gain_from_lib(lib_id, nr_books_to_pick) : 0;

            // No time left or only duplicates: worthless for the whole subtree, undone by the trail
            if (gain == 0)
            {
                is_dead[lib_id] = 1;
                dead_trail.push_back(lib_id);
                continue;
            }

            pool_ids[pool_size] = lib_id;
            pool_order[pool_size] = pool_size;
            pool_density[pool_size] = static_cast<double>(gain) / std::max(1, data.library_info[lib_id].signup_cost);
            if (++pool_size == EXPL_SPACE)
                break;
        }

        // 2. Take the top MAX_CANDIDATES by marginal density
        const int count = std::min(pool_size, MAX_CANDIDATES);
        std::partial_sort(pool_order.begin(), pool_order.begin() + count, pool_order.begin() + pool_size,
                          [&](int lhs, int rhs) {
                              if (pool_density[lhs] != pool_density[rhs])
                                  return pool_density[lhs] > pool_density[rhs];
                              return lhs < rhs;   // tie -> earlier in urgency order
                          });

        for (int i = 0; i < count; ++i)
            candidate_buffer[i] = pool_ids[pool_order[i]];

        return count;
    }

    bool is_timer_expired()
    {
        const auto now = std::chrono::steady_clock::now();
        auto elapsed = duration_cast<std::chrono::minutes>(now - start_time);
        return elapsed.count() >= 5;
    }

    [[nodiscard]]
    int get_raw_score_gain_from_lib(int lib_id, int nr_books_to_pick) const
    {
        const Library& lib = data.library_info[lib_id];

        int scanned_from_lib = 0;
        long long score_gained = 0;
        for (int book_id: lib.books_by_raw_score)
            if (!state.is_book_scanned_anywhere(book_id))
            {
                score_gained += data.score_per_book[book_id];

                if (++scanned_from_lib == nr_books_to_pick)
                    break;
            }
        return score_gained;
    }

    // Based on the current simulation time, returns the numbers of books that can be scanned from a given library
    [[nodiscard]]
    int get_books_to_pick(int lib_id) const
    {
        const Library& lib = data.library_info[lib_id];
        const long long scan_days = static_cast<long long>(data.total_days) - state.simulation_day - lib.signup_cost;
        const long long capacity = std::max(0LL, scan_days) * lib.books_per_day;
        return static_cast<int>(std::min<long long>(capacity, lib.books_by_adjusted_score.size()));
    }
};