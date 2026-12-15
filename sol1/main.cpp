#include <iostream>
#include <array>

#include "Data.h"
#include "decision_tree_solver.h"
#include "hill_climber.h"

int main()
{
    const std::string in_prefix = "../../input_files/";
    const std::string out_prefix = "../../output_files/sol1/";

    const std::array<std::pair<std::string, int>, 6> input_files = {{
         {"a_example.txt", 1},
        {"b_read_on.txt", 2},
        {"c_incunabula.txt", 5},
        {"d_tough_choices.txt", 10},
        {"e_so_many_books.txt", 10},
        {"f_libraries_of_the_world.txt", 10}
    }};

    for (const auto& [input_file, max_duration_minutes] : input_files)
    {
        std::cout << "Now working on " << input_file;
        Data data(in_prefix + input_file);
        std::cout << ". Input processed.\n";

        decision_tree_solver solver(data, max_duration_minutes);
        auto best_state = solver.get_best_allocation();
        std::cout << "LDS score: " << best_state.total_score << std::endl;

        hill_climber climber(data, best_state);
        climber.run();
        std::cout << "Score after hill climbing: " << best_state.total_score << std::endl;

        const auto out_filename = out_prefix + input_file.substr(0, (input_file.find('.'))) + ".out";
        Data::write_to_file(out_filename, best_state.to_result());
    }
    return 0;
}
