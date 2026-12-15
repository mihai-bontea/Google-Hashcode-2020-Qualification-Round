#pragma once

#include <algorithm>
#include <climits>
#include <optional>
#include <vector>

#include "simulation_state.h"

/*
 * Improves a finished simulation_state without changing the relative order of the chosen libraries.
 *
 * Moves (each one only ever increases total_score):
 *  1. fill_free_capacity     - libraries with unused scanning capacity scan their best unscanned books
 *  2. resolve_duplicates     - a book scanned by several libraries is dropped from the library that can
 *                              replace it with the most valuable unscanned book
 *  3. swap_within_libraries  - inside one library, swap scanned books for unscanned ones with a higher raw score
 *                              (the decision tree picked books by adjusted score, so these exist)
 *  4. relocate_chains        - move a uniquely scanned book b from library A to library B (which also holds it
 *                              and has a cheap slot), freeing a slot in A for an unscanned book only A has
 *  5. drop_useless_libraries - remove libraries whose books are all scanned elsewhere; every later library
 *                              starts earlier, so it gains capacity (order of the rest is unchanged)
 */
class hill_climber
{
public:
    hill_climber(const Data& data, simulation_state& state)
            : data(data)
            , state(state)
            , capacity(data.nr_libraries, 0)
            , is_chosen(data.nr_libraries, 0)
    {}

    // Applies all moves until none of them improves the score. Returns the score gained.
    long long run()
    {
        const long long initial_score = state.total_score;

        bool improved = true;
        while (improved)
        {
            refresh_capacities();

            improved = false;
            improved |= fill_free_capacity();
            improved |= resolve_duplicates();
            improved |= swap_within_libraries();
            improved |= relocate_chains();
            improved |= drop_useless_libraries();
        }
        return state.total_score - initial_score;
    }

private:
    const Data& data;
    simulation_state& state;

    std::vector<int> capacity;     // max books each chosen library can scan, given its position in the order
    std::vector<char> is_chosen;

    struct swap_move
    {
        int lib_id, out_book, in_book;
    };

    struct slot
    {
        int book;        // book to eject, or -1 for a free slot
        long long loss;  // score lost by ejecting it
    };

    struct chain_move
    {
        int from_lib, to_lib, moved_book, new_book;
        long long gain;
    };

    void refresh_capacities()
    {
        std::fill(capacity.begin(), capacity.end(), 0);
        std::fill(is_chosen.begin(), is_chosen.end(), 0);

        long long day = 0;
        for (int lib_id : state.chosen_libs_in_order)
        {
            const Library& lib = data.library_info[lib_id];
            const long long scan_days = static_cast<long long>(data.total_days) - day - lib.signup_cost;
            const long long cap = std::max(0LL, scan_days) * lib.books_per_day;

            capacity[lib_id] = static_cast<int>(std::min<long long>(cap, lib.books_by_raw_score.size()));
            is_chosen[lib_id] = 1;
            day += lib.signup_cost;
        }
    }

    // Score gained by scanning this book now
    [[nodiscard]] long long add_value(int book_id) const
    {
        return state.scan_count[book_id] == 0 ? data.score_per_book[book_id] : 0;
    }

    // Score lost by unscanning one copy of this book now
    [[nodiscard]] long long remove_loss(int book_id) const
    {
        return state.scan_count[book_id] == 1 ? data.score_per_book[book_id] : 0;
    }

    // Highest raw scoring book of the library that isn't scanned anywhere, or -1
    [[nodiscard]] int best_unscanned_book(int lib_id) const
    {
        for (int book_id : data.library_info[lib_id].books_by_raw_score)
            if (state.scan_count[book_id] == 0)
                return data.score_per_book[book_id] > 0 ? book_id : -1;
        return -1;
    }

    // Cheapest place in a library to put one more book: a free slot, or the scanned book with the lowest loss
    [[nodiscard]] slot cheapest_slot(int lib_id) const
    {
        if (state.books_scanned_from_lib[lib_id] < capacity[lib_id])
            return {-1, 0};

        slot best{-1, LLONG_MAX};
        for (int book_id : data.library_info[lib_id].books_by_raw_score)
        {
            if (!state.is_book_scanned_in_lib(lib_id, book_id))
                continue;

            const long long loss = remove_loss(book_id);
            if (loss < best.loss)
            {
                best = {book_id, loss};
                if (loss == 0)
                    break;
            }
        }
        return best;
    }

    // 1. Fill unused capacity
    bool fill_free_capacity()
    {
        bool improved = false;
        for (int lib_id : state.chosen_libs_in_order)
        {
            int free_slots = capacity[lib_id] - state.books_scanned_from_lib[lib_id];
            if (free_slots <= 0)
                continue;

            for (int book_id : data.library_info[lib_id].books_by_raw_score)
            {
                if (free_slots == 0 || data.score_per_book[book_id] == 0)
                    break;
                if (state.scan_count[book_id] != 0)
                    continue;

                state.scan_book(lib_id, book_id);
                --free_slots;
                improved = true;
            }
        }
        return improved;
    }

    // 2. Duplicated books
    bool resolve_duplicates()
    {
        bool improved = false;
        for (int book_id = 0; book_id < data.nr_books; ++book_id)
        {
            while (state.scan_count[book_id] >= 2)
            {
                // Among the libraries that scanned this book, find the one with the best unscanned replacement
                int best_lib = -1, best_book = -1;
                long long best_gain = 0;

                const auto [beg, end] = data.lib_span_offsets(book_id);
                for (int offset = beg; offset < end; ++offset)
                {
                    if (!state.is_book_scanned_in_lib(offset))
                        continue;

                    const int lib_id = data.book_to_libs[offset];
                    const int replacement = best_unscanned_book(lib_id);
                    if (replacement != -1 && data.score_per_book[replacement] > best_gain)
                    {
                        best_gain = data.score_per_book[replacement];
                        best_lib = lib_id;
                        best_book = replacement;
                    }
                }

                if (best_lib == -1)
                    break;

                // Still scanned elsewhere, so unscanning loses nothing
                state.unscan_book(best_lib, book_id);
                state.scan_book(best_lib, best_book);
                improved = true;
            }
        }
        return improved;
    }

    // 3. Swaps inside one library
    // Pairs the best unscanned books with the cheapest scanned ones while the swap gains score
    [[nodiscard]] std::vector<swap_move> propose_swaps(int lib_id) const
    {
        std::vector<int> ins, outs;
        for (int book_id : data.library_info[lib_id].books_by_raw_score)
        {
            if (state.is_book_scanned_in_lib(lib_id, book_id))
                outs.push_back(book_id);
            else if (state.scan_count[book_id] == 0 && data.score_per_book[book_id] > 0)
                ins.push_back(book_id);   // already in descending raw score order
        }

        std::stable_sort(outs.begin(), outs.end(), [&](int lhs, int rhs) {
            return remove_loss(lhs) < remove_loss(rhs);
        });

        std::vector<swap_move> moves;
        const std::size_t limit = std::min(ins.size(), outs.size());
        for (std::size_t k = 0; k < limit; ++k)
        {
            if (data.score_per_book[ins[k]] <= remove_loss(outs[k]))
                break;
            moves.push_back({lib_id, outs[k], ins[k]});
        }
        return moves;
    }

    bool swap_within_libraries()
    {
        const auto& order = state.chosen_libs_in_order;
        const int nr_chosen = static_cast<int>(order.size());
        std::vector<std::vector<swap_move>> proposals(nr_chosen);

        // Read-only evaluation: safe to run in parallel
        #pragma omp parallel for schedule(dynamic, 8)
        for (int i = 0; i < nr_chosen; ++i)
            proposals[i] = propose_swaps(order[i]);

        // Apply sequentially; libraries share books, so re-check every move against the current state
        bool improved = false;
        for (const auto& lib_moves : proposals)
            for (const auto& move : lib_moves)
            {
                if (add_value(move.in_book) - remove_loss(move.out_book) <= 0)
                    continue;

                state.unscan_book(move.lib_id, move.out_book);
                state.scan_book(move.lib_id, move.in_book);
                improved = true;
            }
        return improved;
    }

    // 4. Relocation chains
    [[nodiscard]] std::optional<chain_move> propose_chain(int from_lib, const std::vector<slot>& slots) const
    {
        const int new_book = best_unscanned_book(from_lib);
        if (new_book == -1)
            return std::nullopt;

        chain_move best{-1, -1, -1, -1, 0};
        for (int book_id : data.library_info[from_lib].books_by_raw_score)
        {
            // Only books scanned solely here are worth moving; duplicates are handled by the swaps
            if (state.scan_count[book_id] != 1 || !state.is_book_scanned_in_lib(from_lib, book_id))
                continue;

            const auto [beg, end] = data.lib_span_offsets(book_id);
            for (int offset = beg; offset < end; ++offset)
            {
                const int to_lib = data.book_to_libs[offset];
                if (to_lib == from_lib || !is_chosen[to_lib] || state.is_book_scanned_in_lib(offset))
                    continue;

                const long long gain = data.score_per_book[new_book] - slots[to_lib].loss;
                if (gain > best.gain)
                    best = {from_lib, to_lib, book_id, new_book, gain};
            }
        }

        if (best.from_lib == -1)
            return std::nullopt;
        return best;
    }

    bool apply_chain(const chain_move& move)
    {
        // Re-validate against the current state
        if (state.scan_count[move.new_book] != 0)
            return false;
        if (!state.is_book_scanned_in_lib(move.from_lib, move.moved_book) ||
            state.is_book_scanned_in_lib(move.to_lib, move.moved_book))
            return false;

        const slot target = cheapest_slot(move.to_lib);
        if (target.loss == LLONG_MAX || data.score_per_book[move.new_book] - target.loss <= 0)
            return false;

        if (target.book != -1)
            state.unscan_book(move.to_lib, target.book);
        state.scan_book(move.to_lib, move.moved_book);     // moved_book now scanned twice...
        state.unscan_book(move.from_lib, move.moved_book); // ...so this loses nothing
        state.scan_book(move.from_lib, move.new_book);
        return true;
    }

    bool relocate_chains()
    {
        const auto& order = state.chosen_libs_in_order;
        const int nr_chosen = static_cast<int>(order.size());

        std::vector<slot> slots(data.nr_libraries, slot{-1, LLONG_MAX});
        #pragma omp parallel for schedule(dynamic, 8)
        for (int i = 0; i < nr_chosen; ++i)
            slots[order[i]] = cheapest_slot(order[i]);

        std::vector<std::optional<chain_move>> proposals(nr_chosen);
        #pragma omp parallel for schedule(dynamic, 8)
        for (int i = 0; i < nr_chosen; ++i)
            proposals[i] = propose_chain(order[i], slots);

        bool improved = false;
        for (const auto& proposal : proposals)
            if (proposal && apply_chain(*proposal))
                improved = true;
        return improved;
    }

    // 5. Libraries that contribute nothing
    bool drop_useless_libraries()
    {
        auto& order = state.chosen_libs_in_order;
        for (std::size_t i = 0; i < order.size(); ++i)
        {
            const int lib_id = order[i];
            const Library& lib = data.library_info[lib_id];

            long long contribution = 0;
            for (int book_id : lib.books_by_raw_score)
                if (state.is_book_scanned_in_lib(lib_id, book_id))
                    contribution += remove_loss(book_id);
            if (contribution != 0)
                continue;

            // Every scanned book is also scanned elsewhere (or worth 0): removing the library loses nothing
            for (int book_id : lib.books_by_raw_score)
                if (state.books_scanned_from_lib[lib_id] && state.is_book_scanned_in_lib(lib_id, book_id))
                    state.unscan_book(lib_id, book_id);

            order.erase(order.begin() + static_cast<std::ptrdiff_t>(i));
            state.simulation_day -= lib.signup_cost;

            // All later libraries start signup_cost days earlier: use the extra capacity
            refresh_capacities();
            fill_free_capacity();
            return true;   // one at a time, contributions change after every removal
        }
        return false;
    }
};