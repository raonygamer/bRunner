#include "Run.hpp"

// On Android, SDL's activity loads libmain.so and calls its main, which SDL_main.h renames
// to SDL_main.
#include <SDL3/SDL_main.h>

int main(int argc, char** argv)
{
    return runner::run(argc, argv);
}
