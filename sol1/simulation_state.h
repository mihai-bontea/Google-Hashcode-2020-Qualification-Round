#pragma once
#include "Data.h"
#include <cstdint>

class simulation_state
{
public:
    const Data& data;
    long long total_score;
    int simulation_day;

    std::vector<std::uint8_t> scan_count;
    std::vector<int> books_scanned_from_lib, chosen_libs_in_order;
    std::vector<bool> book_to_libs_scanned;

    explicit simulation_state(const Data& data)
    : data(data)
    , total_score(0)
    , simulation_day(0)
    , scan_count(data.nr_books, 0)
    , books_scanned_from_lib(data.nr_libraries, 0)
    , book_to_libs_scanned(data.book_to_libs.size() , false)
    {
        chosen_libs_in_order.reserve(data.nr_libraries);
    }

    simulation_state(const simulation_state&) = default;

    simulation_state& operator=(const simulation_state& other)
    {
        if (this == &other)
            return *this;

        total_score = other.total_score;
        simulation_day = other.simulation_day;

        scan_count = other.scan_count;
        books_scanned_from_lib = other.books_scanned_from_lib;
        chosen_libs_in_order = other.chosen_libs_in_order;
        book_to_libs_scanned = other.book_to_libs_scanned;

        return *this;
    }

    [[nodiscard]]
    inline bool is_book_scanned_in_lib(int lib_id, int book_id) const
    {
        const int offset = data.get_membership_offset(lib_id, book_id);
        return offset != -1 && book_to_libs_scanned[offset];
    }

    [[nodiscard]]
    inline bool is_book_scanned_in_lib(int offset) const
    {
        return book_to_libs_scanned[offset];
    }

    [[nodiscard]]
    inline bool is_book_scanned_anywhere(int book_id) const
    {
        return scan_count[book_id];
    }

    // Based on the current simulation time, returns the numbers of books that can be scanned from a given library
    [[nodiscard]]
    int get_books_to_pick(int lib_id) const
    {
        const Library& lib = data.library_info[lib_id];
        const long long scan_days = static_cast<long long>(data.total_days) - simulation_day - lib.signup_cost;
        const long long capacity = std::max(0LL, scan_days) * lib.books_per_day;
        return static_cast<int>(std::min<long long>(capacity, lib.books_by_adjusted_score.size()));
    }

    // Based on the current simulation time and books scanned thus far, returns the maximum score gain
    // that can be obtained from this library
    [[nodiscard]]
    int get_raw_score_gain_from_lib(int lib_id) const
    {
        const int nr_books_to_pick = get_books_to_pick(lib_id);
        // There's no time left in the simulation to scan any book from this library
        if (!nr_books_to_pick)
            return 0;

        const Library& lib = data.library_info[lib_id];

        int scanned_from_lib = 0;
        long long score_gained = 0;
        for (int book_id: lib.books_by_raw_score)
            if (!is_book_scanned_anywhere(book_id))
            {
                score_gained += data.score_per_book[book_id];

                if (++scanned_from_lib == nr_books_to_pick)
                    break;
            }
        return score_gained;
    }

    void scan_book(int lib_id, int book_id)
    {
        books_scanned_from_lib[lib_id]++;

        const int offset = data.get_membership_offset(lib_id, book_id);
        assert(!book_to_libs_scanned[offset] && "intra-library duplicate - invariant violated");

        // book_id is now marked as scanned as part of lib_id
        book_to_libs_scanned[offset] = true;

        // Update score for the first scan of a book
        if (scan_count[book_id]++ == 0)
            total_score += data.score_per_book[book_id];
    }

    void unscan_book(int lib_id, int book_id)
    {
        books_scanned_from_lib[lib_id]--;

        const int offset = data.get_membership_offset(lib_id, book_id);
        assert(book_to_libs_scanned[offset] && "unscanning a book this library didn't scan");

        // book_id is no longer scanned as part of lib_id
        book_to_libs_scanned[offset] = false;

        // Losing the last copy removes the book's score contribution
        if (--scan_count[book_id] == 0)
            total_score -= data.score_per_book[book_id];
    }

    void unscan_library(int lib_id)
    {
        // pop_back is good enough as the libraries are always removed in order
        chosen_libs_in_order.pop_back();

        const Library& lib = data.library_info[lib_id];
        for (int book_id : lib.books_by_adjusted_score)
            if (scan_count[book_id] && is_book_scanned_in_lib(lib_id, book_id))
            {
                unscan_book(lib_id, book_id);

                if (!books_scanned_from_lib[lib_id])
                    break;
            }

        // Roll back simulation time
        simulation_day -= lib.signup_cost;
    }

    void pick_books_from_lib_adjusted(int lib_id)
    {
        const int nr_books_to_pick = get_books_to_pick(lib_id);

        // Keep track of the chosen libraries in order (needed to construct the output)
        chosen_libs_in_order.push_back(lib_id);

        int books_picked = 0;

        const Library& lib = data.library_info[lib_id];
        for (int book_id : lib.books_by_adjusted_score)
            if (!is_book_scanned_anywhere(book_id))
            {
                scan_book(lib_id, book_id);

                // Reached limit
                if (++books_picked == nr_books_to_pick)
                    break;
            }
        // There weren't enough unique books to scan until capacity
        // => scan some more rare yet already scanned books
        if (books_picked != nr_books_to_pick)
            pick_duplicated_books_from_lib(lib_id, nr_books_to_pick - books_picked);

        // Advance simulation time
        simulation_day += lib.signup_cost;
    }

    [[nodiscard]]
    Result to_result() const
    {
        std::vector<std::vector<int>> books_scanned_in_lib(data.nr_libraries);
        for (int book_id = 0; book_id < data.nr_books; ++book_id)
            for (int lib_id : data.libraries_with_book(book_id))
                if (is_book_scanned_in_lib(lib_id, book_id))
                    books_scanned_in_lib[lib_id].push_back(book_id);

        return {chosen_libs_in_order, books_scanned_in_lib};
    }

private:
    void pick_duplicated_books_from_lib(int lib_id, int books_to_pick)
    {
        int books_picked = 0;

        const Library& lib = data.library_info[lib_id];
        for (int book_id : lib.books_by_adjusted_score)
            if (!is_book_scanned_in_lib(lib_id, book_id))
            {
                scan_book(lib_id, book_id);

                // Reached limit
                if (++books_picked == books_to_pick)
                    break;
            }
    }
};