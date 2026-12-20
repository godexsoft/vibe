// Fixture for lint_runner_cases: `Throw` is an exit call for optional-access but not for use-after-move,
// so the use below is reported only when use-after-move's policy replaces optional-access's.
#include <string>
#include <utility>

void
Throw();

void
consume(std::string value);

void
moveThenThrow(std::string text)
{
    consume(std::move(text));
    Throw();
    consume(text);
}
