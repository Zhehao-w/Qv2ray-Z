#include "CatchRunner.hpp"

#include <catch2/catch_session.hpp>

int RunCatchTests(int argc, char *argv[])
{
    return Catch::Session().run(argc, argv);
}
