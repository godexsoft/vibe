#include "app/application.hpp"
#include "app/command_line.hpp"
#include "util/monadic_pipe.hpp"  // IWYU pragma: keep
#include "util/output.hpp"

#include <fn/and_then.hpp>
#include <fn/or_else.hpp>

#include <span>

int
main(int argc, char* argv[])
{
    vibe::output::installLogger();
    auto const outcome = vibe::app::parseCommandLine(std::span(argv, argc))
        | fn::and_then(vibe::app::configureConcurrency)
        | fn::and_then(vibe::app::configureOutput)
        | fn::and_then(vibe::app::runCommand)
        | fn::or_else(vibe::app::reportFailure);

    vibe::output::finish();

    return vibe::app::exitCode(outcome);
}
