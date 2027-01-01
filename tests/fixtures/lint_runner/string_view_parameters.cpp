#include <string_view>

// Each parameter whose name starts with "bad" is a finding; no other parameter is.
void
declared(char const* bad1, int count);
// clang-format off
void withDefault(const char* bad2 = "text");
// clang-format on
void
constant(char const* const bad3);
char const*
returned(int count, char const* bad4);

struct Table {
    explicit Table(char const* bad5);

    int
    operator[](char const* key) const;
    int
    operator[](std::string_view key) const;

    void
    set(char const* bad6, std::string_view value);
    void
    set(std::string_view key);
    void
    set(int key, char const* value);
    void
    set(int key, std::string_view value);
};

struct Other {
    int
    operator[](char const* bad7) const;
};

void
Table::set(char const* bad8, std::string_view value)
{
    auto const print = [](char const* bad9, auto& target) { target = bad9; };
}

void
others(char* buffer, unsigned char const* bytes, char const** list, char const*& slot, char const* names[]);
void
callback(void (*done)(char const* message));
using Callback = void (*)(char const* message);
int
print(char const* format, ...);
int
operator""_length(char const* digits);

extern "C" void
single(char const* name);
extern "C" {
void
grouped(char const* name);
}

void
accepted(char const* name);  // NOLINT(prefer-string-view) passed to a C function

int
main(int count, char const* const* arguments)
{
    char const* const text = "void quoted(char const* text);";
}
