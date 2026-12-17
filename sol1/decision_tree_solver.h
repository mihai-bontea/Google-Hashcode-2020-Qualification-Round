#pragma once

#include <array>
#include <chrono>

#define EXPL_SPACE 600
#define MAX_CANDIDATES 25

#include "simulation_state.h"
#include "library_urgency.h"

class decision_tree_solver
{
public:
    explicit decision_tree_solver(const Data& data, int max_duration_minutes)
    : data(data)
    , state(data)
    , best_state(data)
    , libs_id_order(data.nr_libraries)
    , best_score_at_depth(data.nr_libraries + 1, 0)
    , start_time(std::chrono::steady_clock::now())
    , max_duration_minutes(max_duration_minutes)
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

    simulation_state get_best_allocation()
    {
        for (int max_discrepancies = 0; !is_timer_expired(); max_discrepancies += 5)
            search(0, max_discrepancies);
        return best_state;
    }

private:
    const Data& data;
    simulation_state state, best_state;
    std::vector<int> libs_id_order;
    std::vector<long long> best_score_at_depth; // Maybe remove
    std::vector<bool> is_library_worthless;

    Result final_result;

    const std::chrono::steady_clock::time_point start_time;
    int max_duration_minutes;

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
        const int count = fill_top_candidates_parallel(candidate_buffer);

        for (int rank = 0; rank < count && rank <= discrepancies_left; ++rank)
        {
            if (is_timer_expired()) return;
            const int lib_id = candidate_buffer[rank];

            // Proceed with this library
            state.pick_books_from_lib_adjusted(lib_id);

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

            const long long gain = state.get_raw_score_gain_from_lib(lib_id);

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

    static constexpr int MIN_CHUNK = 64;

    [[nodiscard]]
    int fill_top_candidates_parallel(std::array<int, MAX_CANDIDATES>& candidate_buffer)
    {
        std::array<int, EXPL_SPACE> pool_ids, pool_order;
        std::array<double, EXPL_SPACE> pool_density;
        std::array<int, EXPL_SPACE> chunk_ids;
        std::array<long long, EXPL_SPACE> chunk_gains;

        int pool_size = 0;
        std::size_t next = 0;
        const std::size_t nr_libs = libs_id_order.size();

        // 1. Fill the pool chunk by chunk, keeping the urgency order
        while (pool_size < EXPL_SPACE && next < nr_libs)
        {
            // 1a. Gather the next live libraries
            const int target = std::min(EXPL_SPACE, std::max(EXPL_SPACE - pool_size, MIN_CHUNK));
            int chunk_size = 0;
            while (chunk_size < target && next < nr_libs)
            {
                const int lib_id = libs_id_order[next++];
                if (!state.books_scanned_from_lib[lib_id] && !is_dead[lib_id])
                    chunk_ids[chunk_size++] = lib_id;
            }

            // 1b. Compute their gains in parallel: read-only on state
            #pragma omp parallel for schedule(dynamic, 4) if(chunk_size >= 32)
            for (int i = 0; i < chunk_size; ++i)
                chunk_gains[i] = state.get_raw_score_gain_from_lib(chunk_ids[i]);

            // 1c. Merge in urgency order
            for (int i = 0; i < chunk_size; ++i)
            {
                const int lib_id = chunk_ids[i];
                if (chunk_gains[i] == 0)
                {
                    is_dead[lib_id] = 1;
                    dead_trail.push_back(lib_id);
                    continue;
                }
                if (pool_size == EXPL_SPACE)
                    continue;   // pool full: the rest of the chunk is only checked for dead libraries

                pool_ids[pool_size] = lib_id;
                pool_order[pool_size] = pool_size;
                pool_density[pool_size] = static_cast<double>(chunk_gains[i]) / std::max(1, data.library_info[lib_id].signup_cost);
                ++pool_size;
            }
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
        return elapsed.count() >= max_duration_minutes;
    }
};