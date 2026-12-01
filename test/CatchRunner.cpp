#include "CatchRunner.hpp"

#define CATCH_CONFIG_RUNNER
#include "catch.hpp"

int RunCatchTests(int argc, char *argv[])
{
    return Catch::Session().run(argc, argv);
}
