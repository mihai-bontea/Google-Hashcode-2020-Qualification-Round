#pragma once
#include <iostream>
#include <fstream>
#include <vector>
#include <cmath>
#include <algorithm>
#include <span>
#include <set>
#include <cassert>

struct Result
{
    std::vector<int> libs_in_order;
    std::vector<std::vector<int>> books_scanned_in_lib;
};

struct Library
{
    int signup_cost, books_per_day;
    std::vector<int> books_by_adjusted_score, books_by_raw_score;

    Library(int signup_cost, int books_per_day, const std::vector<int>& books)
    : signup_cost(signup_cost)
    , books_per_day(books_per_day)
    , books_by_adjusted_score(books)
    , books_by_raw_score(books)
    {}
};

struct Data
{
    int nr_books, nr_libraries, total_days;
    std::vector<int> score_per_book;
    std::vector<double> rarity_adjusted_score;

    std::vector<Library> library_info;

    int max_books_in_lib = 0;

    std::vector<int> book_to_libs, book_to_libs_offsets;

    void adjust_score_to_book_rarity(const std::vector<int>& book_frequency, double rarity_weight)
    {
        rarity_adjusted_score.reserve(nr_books);
        for (int i = 0; i < nr_books; ++i)
        {
            // Unobtainable books have 0 score
            if (book_frequency[i] == 0)
            {
                rarity_adjusted_score.push_back(0.0);
                continue;
            }
            const double rarity_factor = std::pow(book_frequency[i], rarity_weight);
            rarity_adjusted_score.push_back(score_per_book[i] / rarity_factor);
        }
    }

    void fill_book_to_libs(const std::vector<int>& book_frequency)
    {
        // Obtain offsets via prefix sum
        book_to_libs_offsets.assign(nr_books + 1, 0);
        for (int i = 0; i < nr_books; ++i)
            book_to_libs_offsets[i + 1] = book_to_libs_offsets[i] + book_frequency[i];

        book_to_libs.resize(book_to_libs_offsets[nr_books]);

        // A cursor copy of the offsets tracks the next free slot per book.
        std::vector<int> cursor(book_to_libs_offsets.begin(), book_to_libs_offsets.end());
        for (int lib = 0; lib < nr_libraries; ++lib)
            for (int book_id : library_info[lib].books_by_adjusted_score)
                book_to_libs[cursor[book_id]++] = lib;
    }

    void sort_libraries_by_score()
    {
        // Re-order the books in libraries by adjusted score
        for (auto & library : library_info)
            std::sort(library.books_by_adjusted_score.begin(), library.books_by_adjusted_score.end(), [&](int lhs, int rhs){
                return rarity_adjusted_score[lhs] > rarity_adjusted_score[rhs];
            });

        // Re-order the books in libraries by raw score
        for (auto & library : library_info)
            std::sort(library.books_by_raw_score.begin(), library.books_by_raw_score.end(), [&](int lhs, int rhs){
                return score_per_book[lhs] > score_per_book[rhs];
            });
    }

    [[nodiscard]]
    std::span<const int> libraries_with_book(int book_id) const
    {
        return { book_to_libs.data() + book_to_libs_offsets[book_id],
                 book_to_libs.data() + book_to_libs_offsets[book_id + 1] };
    }

    [[nodiscard]]
    std::pair<int,int> lib_span_offsets(int book_id) const
    {
        return { book_to_libs_offsets[book_id], book_to_libs_offsets[book_id + 1] };
    }

    Data(const std::string filename, double rarity_weight = 1.0)
    {
        std::ifstream fin(filename);
        fin >> nr_books >> nr_libraries >> total_days;

        score_per_book.reserve(nr_books);
        for (int i = 0; i < nr_books; ++i)
        {
            int score;
            fin >> score;
            score_per_book.push_back(score);
        }

        std::vector<int> book_frequency(nr_books, 0);

        library_info.reserve(nr_libraries);
        for (int i = 0; i < nr_libraries; ++i)
        {
            int books_in_lib, signup_cost, books_per_day;
            fin >> books_in_lib >> signup_cost >> books_per_day;

            std::vector<int> books;
            books.reserve(books_in_lib);

            for (int j = 0; j < books_in_lib; ++j)
            {
                int book_id;
                fin >> book_id;
                ++book_frequency[book_id];
                books.push_back(book_id);
            }
            std::set<int> unique_books_in_lib(books.begin(), books.end());
            assert(unique_books_in_lib.size() == books.size());

            library_info.emplace_back(signup_cost, books_per_day, books);
        }

        // Adjust score to account for rarity: common books' score will be reduced
        adjust_score_to_book_rarity(book_frequency, rarity_weight);

        // Build a CSR style way of querying in which libraries does a book appear
        fill_book_to_libs(book_frequency);

        // Keep books in libraries sorted by both raw score and adjusted by rarity score
        sort_libraries_by_score();
    }

    [[nodiscard]]
    int get_membership_offset(int lib_id, int book_id) const
    {
        const int beg = book_to_libs_offsets[book_id];
        const int end = book_to_libs_offsets[book_id + 1];

        // Can apply binary search since data is sorted: O(log 18)
        auto it = std::lower_bound(book_to_libs.begin() + beg, book_to_libs.begin() + end, lib_id);

        if (it == book_to_libs.begin() + end || *it != lib_id)
            return -1;

        return int(it - book_to_libs.begin());
    }

    static void write_to_file(const std::string& filename, const Result& result)
    {
        std::ofstream fout(filename);
        fout << result.libs_in_order.size() << '\n';
        for (int lib_id : result.libs_in_order)
        {
            fout << lib_id << " " << result.books_scanned_in_lib[lib_id].size() << '\n';
            for (int book_id : result.books_scanned_in_lib[lib_id])
                fout << book_id << " ";
            fout << '\n';
        }
    }
};