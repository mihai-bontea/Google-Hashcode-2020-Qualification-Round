#include <iostream>
#include <array>

#include "Data.h"
#include "decision_tree_solver.h"

int main()
{
    const std::string in_prefix = "../../input_files/";
    const std::string out_prefix = "../../output_files/sol1/";

    const std::array<std::string, 6> input_files = {"a_example.txt", "b_read_on.txt", "c_incunabula.txt", "d_tough_choices.txt",
                                                    "e_so_many_books.txt", "f_libraries_of_the_world.txt"};

    for (const auto& input_file : input_files)
    {
        if (input_file == "a_example.txt")
            continue;

        std::cout << "Now working on " << input_file;
        Data data(in_prefix + input_file);
        std::cout << ". Input processed.\n";

//        std::cout << "number libraries: " << data.nr_libraries << std::endl;

        decision_tree_solver solver(data);
        Result result = solver.get_best_allocation();
        std::cout << "The best result has score = " << result.total_score << std::endl << std::endl;

//        const auto out_filename = out_prefix + input_file.substr(0, (input_file.find('.'))) + ".out";
//        data.write_to_file(out_filename, result);
    }

    return 0;
}
