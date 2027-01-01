#include "lua/detail/tui_bindings.hpp"

#include "util/output.hpp"

#include <ftxui/component/app.hpp>
#include <ftxui/component/component.hpp>
#include <ftxui/component/event.hpp>
#include <ftxui/dom/elements.hpp>
#include <ftxui/dom/node.hpp>
#include <ftxui/screen/color.hpp>
#include <ftxui/screen/screen.hpp>
#include <ftxui/screen/terminal.hpp>
#include <sol/sol.hpp>

#include <array>
#include <charconv>
#include <cstddef>
#include <cstdint>
#include <exception>
#include <format>
#include <optional>
#include <ranges>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <vector>

namespace vibe::lua::detail {

constexpr auto kUp = "up";
constexpr auto kDown = "down";
constexpr auto kLeft = "left";
constexpr auto kRight = "right";
constexpr auto kEnter = "enter";
constexpr auto kEscape = "escape";
constexpr auto kBackspace = "backspace";
constexpr auto kDelete = "delete";
constexpr auto kTab = "tab";
constexpr auto kShiftTab = "shift+tab";
constexpr auto kHome = "home";
constexpr auto kEnd = "end";
constexpr auto kPageup = "pageup";
constexpr auto kPagedown = "pagedown";
constexpr auto kBlack = "black";
constexpr auto kRed = "red";
constexpr auto kGreen = "green";
constexpr auto kYellow = "yellow";
constexpr auto kBlue = "blue";
constexpr auto kMagenta = "magenta";
constexpr auto kCyan = "cyan";
constexpr auto kWhite = "white";
constexpr auto kGray = "gray";
constexpr auto kDarkgray = "darkgray";
constexpr auto kValue = "value";
constexpr auto kText = "text";
constexpr auto kParagraph = "paragraph";
constexpr auto kVbox = "vbox";
constexpr auto kChildren = "children";
constexpr auto kHbox = "hbox";
constexpr auto kWindow = "window";
constexpr auto kTitle = "title";
constexpr auto kChild = "child";
constexpr auto kList = "list";
constexpr auto kInput = "input";
constexpr auto kSeparator = "separator";
constexpr auto kFiller = "filler";
constexpr auto kMouse = "mouse";
constexpr auto kX = "x";
constexpr auto kY = "y";
constexpr auto kButton = "button";
constexpr auto kMotion = "motion";
constexpr auto kWheelUp = "wheel_up";
constexpr auto kWheelDown = "wheel_down";
constexpr auto kOther = "other";
constexpr auto kPressed = "pressed";
constexpr auto kReleased = "released";
constexpr auto kMoved = "moved";
constexpr auto kSize = "size";
constexpr auto kWidth = "width";
constexpr auto kHeight = "height";

namespace {

constexpr auto kKind = "kind";
constexpr auto kStyle = "style";
constexpr auto kQuitMarker = "__vibeTuiQuit";

/**
 * @brief Named keys passed to `update` as `event.key`; characters are passed as themselves.
 *
 * Built on first use: the `ftxui::Event` constants are globals in another library, so copying them
 * during static initialization can see them still empty, and then no named key ever matches.
 *
 * @return The FTXUI events paired with their names.
 */
auto const&
namedKeys()
{
    static auto const kNamedKeys = std::to_array<std::pair<ftxui::Event, std::string_view>>({
        {ftxui::Event::ArrowUp, kUp},
        {ftxui::Event::ArrowDown, kDown},
        {ftxui::Event::ArrowLeft, kLeft},
        {ftxui::Event::ArrowRight, kRight},
        {ftxui::Event::Return, kEnter},
        {ftxui::Event::Escape, kEscape},
        {ftxui::Event::Backspace, kBackspace},
        {ftxui::Event::Delete, kDelete},
        {ftxui::Event::Tab, kTab},
        {ftxui::Event::TabReverse, kShiftTab},
        {ftxui::Event::Home, kHome},
        {ftxui::Event::End, kEnd},
        {ftxui::Event::PageUp, kPageup},
        {ftxui::Event::PageDown, kPagedown},
    });

    return kNamedKeys;
}

auto const kColors = std::to_array<std::pair<std::string_view, ftxui::Color>>({
    {kBlack, ftxui::Color::Black},
    {kRed, ftxui::Color::RedLight},
    {kGreen, ftxui::Color::GreenLight},
    {kYellow, ftxui::Color::YellowLight},
    {kBlue, ftxui::Color::BlueLight},
    {kMagenta, ftxui::Color::MagentaLight},
    {kCyan, ftxui::Color::CyanLight},
    {kWhite, ftxui::Color::White},
    {kGray, ftxui::Color::GrayLight},
    {kDarkgray, ftxui::Color::GrayDark},
});

/**
 * @brief A named color, or `#rrggbb`.
 */
ftxui::Color
colorNamed(std::string_view name)
{
    constexpr std::size_t kHexColorLength = 7;
    constexpr int kHexRadix = 16;
    constexpr unsigned kRedShift = 16U;
    constexpr unsigned kGreenShift = 8U;

    for (auto const& [known, color] : kColors) {
        if (known == name)
            return color;
    }

    if (name.size() == kHexColorLength && name.front() == '#') {
        std::uint32_t rgb = 0;
        auto const [end, error] = std::from_chars(name.data() + 1, name.data() + name.size(), rgb, kHexRadix);
        if (error == std::errc{} && end == name.data() + name.size()) {
            return ftxui::Color::RGB(
                static_cast<std::uint8_t>(rgb >> kRedShift),
                static_cast<std::uint8_t>(rgb >> kGreenShift),
                static_cast<std::uint8_t>(rgb)
            );
        }
    }

    throw sol::error(std::format("vibe.tui: unknown color '{}'", name));
}

/**
 * @brief Applies a style table: `bold`, `dim`, `italic`, `underlined`, `inverted`, `color`,
 * `background`, `border`, `flex`, and an exact `width` or `height` in cells.
 */
ftxui::Element
styled(ftxui::Element element, sol::object const& style)
{
    static constexpr auto kBold = "bold";
    static constexpr auto kDim = "dim";
    static constexpr auto kItalic = "italic";
    static constexpr auto kUnderlined = "underlined";
    static constexpr auto kInverted = "inverted";
    static constexpr auto kColor = "color";
    static constexpr auto kBackground = "background";
    static constexpr auto kBorder = "border";
    static constexpr auto kFlex = "flex";
    static constexpr auto kWidth = "width";
    static constexpr auto kHeight = "height";

    if (style.get_type() != sol::type::table)
        return element;

    auto const table = style.as<sol::table>();
    auto const flag = [&](std::string_view name) { return table.get_or(name, false); };
    if (flag(kBold))
        element = ftxui::bold(element);

    if (flag(kDim))
        element = ftxui::dim(element);

    if (flag(kItalic))
        element = ftxui::italic(element);

    if (flag(kUnderlined))
        element = ftxui::underlined(element);

    if (flag(kInverted))
        element = ftxui::inverted(element);

    if (auto const color = table.get<std::optional<std::string>>(kColor))
        element = element | ftxui::color(colorNamed(*color));

    if (auto const background = table.get<std::optional<std::string>>(kBackground))
        element = element | ftxui::bgcolor(colorNamed(*background));

    if (flag(kBorder))
        element = ftxui::border(element);

    if (flag(kFlex))
        element = ftxui::flex(element);

    if (auto const width = table.get<std::optional<int>>(kWidth))
        element = element | ftxui::size(ftxui::WIDTH, ftxui::EQUAL, *width);

    if (auto const height = table.get<std::optional<int>>(kHeight))
        element = element | ftxui::size(ftxui::HEIGHT, ftxui::EQUAL, *height);

    return element;
}

ftxui::Element
toElement(sol::object const& object);

/**
 * @brief Converts the array part of a table, in order; anything else gives no elements.
 */
ftxui::Elements
toElements(sol::object const& children)
{
    ftxui::Elements elements;
    if (children.get_type() != sol::type::table)
        return elements;

    auto const table = children.as<sol::table>();
    elements.append_range(std::views::iota(1uz, table.size() + 1) | std::views::transform([&](std::size_t index) {
                              return toElement(table.get<sol::object>(index));
                          }));

    return elements;
}

/**
 * @brief A scrolling list; the selected item is highlighted and kept in view.
 */
ftxui::Element
listElement(sol::table const& list)
{
    static constexpr auto kSelected = "selected";
    static constexpr auto kItems = "items";

    auto const selected = list.get_or<std::size_t>(kSelected, 0);
    auto rows = toElements(list.get<sol::object>(kItems));
    if (selected >= 1 && selected <= rows.size())
        rows[selected - 1] = ftxui::focus(ftxui::inverted(rows[selected - 1]));

    return ftxui::flex(ftxui::frame(ftxui::vscroll_indicator(ftxui::vbox(std::move(rows)))));
}

/**
 * @brief A one-line text field with a cursor at its end; empty fields show their placeholder.
 */
ftxui::Element
inputElement(sol::table const& input)
{
    static constexpr auto kPlaceholder = "placeholder";
    static constexpr auto kSpace = " ";

    auto const value = input.get_or<std::string>(kValue, "");
    if (value.empty()) {
        auto const placeholder = input.get_or<std::string>(kPlaceholder, "");
        return ftxui::hbox({ftxui::inverted(ftxui::text(kSpace)), ftxui::dim(ftxui::text(placeholder))});
    }

    return ftxui::hbox({ftxui::text(value), ftxui::inverted(ftxui::text(kSpace))});
}

ftxui::Element
toElement(sol::object const& object)
{
    static constexpr auto kVibeTuiAnElementMustBeA =
        "vibe.tui: an element must be a string or a table made by vibe.tui";

    if (object.get_type() == sol::type::string)
        return ftxui::text(object.as<std::string>());

    if (object.get_type() != sol::type::table)
        throw sol::error(kVibeTuiAnElementMustBeA);

    auto const table = object.as<sol::table>();
    auto const kind = table.get_or<std::string>(kKind, "");
    auto const style = table.get<sol::object>(kStyle);
    if (kind == kText)
        return styled(ftxui::text(table.get_or<std::string>(kText, "")), style);

    if (kind == kParagraph)
        return styled(ftxui::paragraph(table.get_or<std::string>(kText, "")), style);

    if (kind == kVbox)
        return styled(ftxui::vbox(toElements(table.get<sol::object>(kChildren))), style);

    if (kind == kHbox)
        return styled(ftxui::hbox(toElements(table.get<sol::object>(kChildren))), style);

    if (kind == kWindow) {
        return styled(
            ftxui::window(
                ftxui::text(table.get_or<std::string>(kTitle, "")), toElement(table.get<sol::object>(kChild))
            ),
            style
        );
    }

    if (kind == kList)
        return styled(listElement(table), style);

    if (kind == kInput)
        return styled(inputElement(table), style);

    if (kind == kSeparator)
        return styled(ftxui::separator(), style);

    if (kind == kFiller)
        return ftxui::filler();

    throw sol::error(std::format("vibe.tui: unknown element kind '{}'", kind));
}

/**
 * @brief The keyboard or mouse event table passed to `update`.
 */
std::optional<sol::table>
eventTable(sol::state_view lua, ftxui::Event event)
{
    static constexpr auto kKey = "key";
    static constexpr auto kCharacter = "character";
    constexpr char kLastControlKey = 26;

    if (event.is_mouse()) {
        auto const& mouse = event.mouse();
        auto const button = [&] {
            switch (mouse.button) {
                case ftxui::Mouse::Left:
                    return kLeft;
                case ftxui::Mouse::Right:
                    return kRight;
                case ftxui::Mouse::WheelUp:
                    return kWheelUp;
                case ftxui::Mouse::WheelDown:
                    return kWheelDown;
                default:
                    return kOther;
            }
        }();
        auto const motion = [&] {
            switch (mouse.motion) {
                case ftxui::Mouse::Pressed:
                    return kPressed;
                case ftxui::Mouse::Released:
                    return kReleased;
                default:
                    return kMoved;
            }
        }();

        return lua.create_table_with(kKey, kMouse, kX, mouse.x, kY, mouse.y, kButton, button, kMotion, motion);
    }

    for (auto const& [known, name] : namedKeys()) {
        if (event == known)
            return lua.create_table_with(kKey, name);
    }

    if (event.is_character())
        return lua.create_table_with(kKey, event.character(), kCharacter, event.character());

    // Control keys arrive as single bytes 1 to 26: Ctrl-A to Ctrl-Z.
    if (auto const& input = event.input(); input.size() == 1 && input.front() >= 1 && input.front() <= kLastControlKey)
        return lua.create_table_with(kKey, std::format("ctrl+{}", static_cast<char>('a' + input.front() - 1)));

    return std::nullopt;
}

/**
 * @brief Removes terminal escape sequences and trailing spaces from a rendered screen.
 */
std::string
plainText(std::string_view rendered)
{
    std::string text;
    for (std::size_t index = 0; index < rendered.size(); ++index) {
        auto const ch = rendered[index];
        if (ch == '\033') {
            // Skip a control sequence up to its final byte, '@' to '~'.
            ++index;
            if (index < rendered.size() && rendered[index] == '[') {
                while (index + 1 < rendered.size() && (rendered[index + 1] < '@' || rendered[index + 1] > '~'))
                    ++index;

                ++index;
            }

            continue;
        }

        if (ch == '\r')
            continue;

        if (ch == '\n') {
            text.erase(text.find_last_not_of(' ') + 1);
        }

        text += ch;
    }

    text.erase(text.find_last_not_of(' ') + 1);

    return text;
}

std::string
render(sol::object const& element, int width, int height)
{
    auto screen = ftxui::Screen::Create(ftxui::Dimension::Fixed(width), ftxui::Dimension::Fixed(height));
    ftxui::Render(screen, toElement(element));

    return plainText(screen.ToString());
}

/**
 * @brief Runs a full-screen interface until `update` returns `vibe.tui.quit(value)` or the user presses Ctrl-C.
 *
 * @return The value given to `vibe.tui.quit`, or nil after Ctrl-C
 */
sol::object
run(sol::table const& spec, sol::this_state state)
{
    static constexpr auto kVibeTuiRunNeedsAnInteractiveTerminal =
        "vibe.tui.run needs an interactive terminal; check vibe.tui.isInteractive() first";
    static constexpr auto kView = "view";
    static constexpr auto kUpdate = "update";
    static constexpr auto kVibeTuiRunNeedsViewAndUpdate = "vibe.tui.run needs view and update functions";
    static constexpr auto kModel = "model";

    sol::state_view lua(state);
    if (!output::isInteractive())
        throw sol::error(kVibeTuiRunNeedsAnInteractiveTerminal);

    auto const view = spec.get<sol::protected_function>(kView);
    auto const update = spec.get<sol::protected_function>(kUpdate);
    if (!view.valid() || !update.valid())
        throw sol::error(kVibeTuiRunNeedsViewAndUpdate);

    auto model = spec.get<sol::object>(kModel);
    sol::object result = sol::lua_nil;
    std::optional<std::string> failure;
    auto app = ftxui::App::Fullscreen();

    // Ctrl-C ends the interface like Esc would, so the spell continues and output is restored;
    // by default FTXUI would raise SIGINT and end the whole process.
    app.ForceHandleCtrlC(false);
    auto const fail = [&](std::string message) {
        failure = std::move(message);
        app.Exit();
    };

    auto const renderer = ftxui::Renderer([&] {
        if (failure.has_value())
            return ftxui::text("");

        auto const drawn = view(model);
        if (!drawn.valid()) {
            fail(drawn.get<sol::error>().what());
            return ftxui::text("");
        }

        try {
            return toElement(drawn.get<sol::object>());
        } catch (std::exception const& error) {
            fail(error.what());
            return ftxui::text("");
        }
    });
    auto const component = ftxui::CatchEvent(renderer, [&](ftxui::Event const& event) {
        if (event == ftxui::Event::CtrlC) {
            app.Exit();
            return true;
        }

        auto const table = eventTable(lua, event);
        if (!table || failure)
            return false;

        auto const updated = update(model, *table);
        if (!updated.valid()) {
            fail(updated.get<sol::error>().what());
            return true;
        }

        auto const next = updated.get<sol::object>();
        if (next.get_type() == sol::type::table && next.as<sol::table>().get_or(kQuitMarker, false)) {
            result = next.as<sol::table>().get<sol::object>(kValue);
            app.Exit();
        } else if (next.get_type() != sol::type::lua_nil) {
            model = next;
        }

        return true;
    });

    output::suspend();
    try {
        app.Loop(component);
    } catch (...) {
        output::resume();
        throw;
    }

    output::resume();

    // The message already carries Lua's error prefix; rethrow it as it is.
    if (failure.has_value())
        throw sol::error(sol::detail::direct_error, *failure);

    return result;
}

}  // namespace

sol::table
createTuiTable(sol::state_view lua)
{
    static constexpr auto kQuit = "quit";
    static constexpr auto kRender = "render";
    static constexpr auto kRun = "run";
    static constexpr auto kIsInteractive = "isInteractive";

    auto tui = lua.create_table();
    tui[kIsInteractive] = output::isInteractive;
    tui[kText] = [](sol::this_state state, std::string const& text, sol::object const& style) {
        return sol::state_view(state).create_table_with(kKind, kText, kText, text, kStyle, style);
    };
    tui[kParagraph] = [](sol::this_state state, std::string const& text, sol::object const& style) {
        return sol::state_view(state).create_table_with(kKind, kParagraph, kText, text, kStyle, style);
    };
    tui[kVbox] = [](sol::this_state state, sol::object const& children, sol::object const& style) {
        return sol::state_view(state).create_table_with(kKind, kVbox, kChildren, children, kStyle, style);
    };
    tui[kHbox] = [](sol::this_state state, sol::object const& children, sol::object const& style) {
        return sol::state_view(state).create_table_with(kKind, kHbox, kChildren, children, kStyle, style);
    };
    tui[kWindow] =
        [](sol::this_state state, std::string const& title, sol::object const& child, sol::object const& style) {
            return sol::state_view(state)
                .create_table_with(kKind, kWindow, kTitle, title, kChild, child, kStyle, style);
        };
    tui[kList] = [](sol::table spec) {
        spec[kKind] = kList;
        return spec;
    };
    tui[kInput] = [](sol::table spec) {
        spec[kKind] = kInput;
        return spec;
    };
    tui[kSeparator] = [](sol::this_state state) { return sol::state_view(state).create_table_with(kKind, kSeparator); };
    tui[kFiller] = [](sol::this_state state) { return sol::state_view(state).create_table_with(kKind, kFiller); };
    tui[kQuit] = [](sol::this_state state, sol::object const& value) {
        return sol::state_view(state).create_table_with(kQuitMarker, true, kValue, value);
    };
    tui[kRender] = render;
    tui[kSize] = [](sol::this_state state) {
        auto const dimensions = ftxui::Terminal::Size();
        return sol::state_view(state).create_table_with(kWidth, dimensions.dimx, kHeight, dimensions.dimy);
    };
    tui[kRun] = run;

    return tui;
}

}  // namespace vibe::lua::detail
