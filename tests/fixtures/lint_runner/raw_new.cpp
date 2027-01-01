#include <memory>
#include <new>

struct Item {
    explicit Item(int);
};

void
allocations(void* storage)
{
    auto* const item = new Item(1);
    auto* const items = new int[4];
    auto const owned = std::shared_ptr<Item>(new Item(2));
    auto const made = std::make_unique<Item>(3);
    ::new (storage) Item(4);
    auto* const accepted = new Item(5);  // NOLINT(no-raw-new)
    char const* const text = "new Item(6)";
}
