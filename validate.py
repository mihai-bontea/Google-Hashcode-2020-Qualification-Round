import json

solutions = ["sol1"]
input_files = ["a_example", "b_read_on", "c_incunabula",
               "d_tough_choices", "e_so_many_books", "f_libraries_of_the_world"]
scoreboard_file = "hashcode_2020_qualification_round_scoreboard.json"


def read_scoreboard(filename):
    with open(filename, 'r', encoding='utf-8') as fin:
        return [team["score"] for team in json.load(fin)["scoreboard"]]


def get_rank_and_percentile(total_score, scoreboard_scores):
    # Teams with an equal score share the rank
    rank = sum(1 for score in scoreboard_scores if score > total_score) + 1
    percentile = 100 * rank / len(scoreboard_scores)
    return rank, percentile


class LibraryInfo:
    def __init__(self, signup_days, books_per_day, books):
        self.signup_days = signup_days
        self.books_per_day = books_per_day
        self.books = books


def read_input_file(filename):
    with open(filename, 'r') as fin:
        nr_books, nr_libraries, total_days = list(map(int, fin.readline().split()))
        score_per_book = list(map(int, fin.readline().split()))

        # Reading library information
        libraries = [
            LibraryInfo(int(signup_days), int(books_per_day), set(map(int, fin.readline().split())))
            for _, signup_days, books_per_day in (fin.readline().split() for _ in range(nr_libraries))
        ]
    return nr_books, nr_libraries, total_days, score_per_book, libraries


def read_solution_file(filename):
    with open(filename, 'r') as fin:
        nr_libs_signed_up = int(fin.readline())

        lib_to_books = [
            (int(lib_id), int(nr_books), list(map(int, fin.readline().split())))
            for lib_id, nr_books in (fin.readline().split() for _ in range(nr_libs_signed_up))
        ]
    return nr_libs_signed_up, lib_to_books


scoreboard_scores = read_scoreboard(scoreboard_file)

for solution in solutions:
    print(f"For {solution} we got:")
    total_score = 0
    missing_files = 0
    for input_file in input_files:
        full_input_path = f"input_files/{input_file}.txt"
        nr_books, nr_libraries, total_days, score_per_book, libraries = read_input_file(full_input_path)

        try:
            full_solution_path = f"output_files/{solution}/{input_file}.out"
            nr_libs_signed_up, lib_to_books = read_solution_file(full_solution_path)
            assert 0 <= nr_libs_signed_up <= nr_libraries

            signed_up = set()
            scanned_books = set()
            signup_day = books_shipped = 0
            for lib_id, nr_books_to_scan, books in lib_to_books:
                # Each library must be described only once
                assert 0 <= lib_id < nr_libraries and lib_id not in signed_up
                signed_up.add(lib_id)

                library = libraries[lib_id]
                # 1 <= K <= N_Y, and the book line must match K
                assert 1 <= nr_books_to_scan <= len(library.books) and len(books) == nr_books_to_scan

                # Books must belong to the library, without duplicates
                assert len(set(books)) == len(books)
                assert all(0 <= book_id < nr_books and book_id in library.books for book_id in books)

                # Only one signup at a time; scanning starts the day after it finishes
                signup_day += library.signup_days
                scan_days = max(0, total_days - signup_day)

                # Books shipped after day D-1 are ignored
                shippable = books[:scan_days * library.books_per_day]
                books_shipped += len(shippable)
                scanned_books.update(shippable)

            # A book scanned multiple times only counts once
            score = sum(score_per_book[book_id] for book_id in scanned_books)
            total_score += score

            print(f"--->For {input_file} we obtained score = {score:,}, books_shipped = {books_shipped:,}, "
                  f"unique_books = {len(scanned_books):,}.\n")

        except FileNotFoundError:
            print(f"Error: File '{full_solution_path}' not found.")
            missing_files += 1

    # Compare the total against the original qualification round scoreboard
    rank, percentile = get_rank_and_percentile(total_score, scoreboard_scores)
    print(f"Total score for {solution} = {total_score:,}")
    print(f"Scoreboard rank = {rank:,} / {len(scoreboard_scores):,} (top {percentile:.2f}%)")
    if missing_files:
        print(f"Warning: {missing_files} solution file(s) missing, the total is incomplete.")
    print()