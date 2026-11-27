#include "application.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <string_view>

int main(int argc, char** argv) {
    bool validation = MOSAIC_DEFAULT_VALIDATION != 0;
    if (argc == 2 && std::string_view(argv[1]) == "--validation") {
        validation = true;
    } else if (argc == 2 && std::string_view(argv[1]) == "--no-validation") {
        validation = false;
    } else if (argc != 1) {
        std::cerr << "Usage: Project-Mosaic [--validation | --no-validation]\n";
        return EXIT_FAILURE;
    }

    try {
        mosaic::Application application(validation);
        application.run();
        return EXIT_SUCCESS;
    } catch (const std::exception& error) {
        std::cerr << "Project Mosaic: " << error.what() << '\n';
        return EXIT_FAILURE;
    }
}
