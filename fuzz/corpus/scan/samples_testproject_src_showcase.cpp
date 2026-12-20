#include "../include/showcase.hpp"

#include <utility>

namespace sample::showcase {

Widget::Widget(int value)
    : value_(value)
{
}

int
Widget::size() const
{
    return value_;
}

int
Widget::value() const&
{
    return value_;
}

int
Widget::value() &&
{
    return std::exchange(value_, 0);
}

int
combine(Widget const& widget, int amount)
{
    return widget.value() + amount;
}

}  // namespace sample::showcase
