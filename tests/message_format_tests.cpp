#include "util/detail/message_format.hpp"

#include <gtest/gtest.h>

namespace vibe::testing {
namespace {

using output::detail::Decoration;
using output::detail::formatMessage;
using output::detail::formatStatus;

TEST(MessageFormatTest, PlainMessagesSpellTheLevel)
{
    EXPECT_EQ(formatMessage("warn", "src/a.cpp:3: unused", Decoration::Plain), "warn: src/a.cpp:3: unused");
    EXPECT_EQ(formatMessage("", "bare text", Decoration::Plain), "bare text");
    EXPECT_EQ(formatMessage("error", "first\nsecond", Decoration::Plain), "error: first\nsecond");
}

TEST(MessageFormatTest, TerminalMessagesShowAColoredSymbol)
{
    EXPECT_EQ(formatMessage("info", "Scanned 3 files", Decoration::Terminal), "\033[1;94m ℹ \033[0m Scanned 3 files");
    EXPECT_EQ(formatMessage("warn", "careful", Decoration::Terminal), "\033[1;93m ▲ \033[0m careful");
    EXPECT_EQ(formatMessage("debug", "detail", Decoration::Terminal), "\033[90m · \033[0m \033[90mdetail\033[0m");
}

TEST(MessageFormatTest, TerminalErrorsUseABackgroundBadgeAndIndentContinuationLines)
{
    EXPECT_EQ(
        formatMessage("error", "failed\nbecause", Decoration::Terminal),
        "\033[1;97;41m ✖ \033[0m \033[91mfailed\n    because\033[0m"
    );
    EXPECT_EQ(formatMessage("fatal", "stop", Decoration::Terminal), "\033[1;93;41m ✖ \033[0m \033[1;91mstop\033[0m");
}

TEST(MessageFormatTest, UnknownLevelsStayPlainOnATerminal)
{
    EXPECT_EQ(formatMessage("note", "text", Decoration::Terminal), "note: text");
}

TEST(MessageFormatTest, StatusLinesFitTheTerminalWidth)
{
    EXPECT_EQ(formatStatus("⠋", "HTML", "Parsing", 0, Decoration::Plain), " ⠋ HTML: Parsing");
    EXPECT_EQ(formatStatus("⠋", "HTML", "1234\t6789", 16, Decoration::Plain), " ⠋ HTML: 1234 6");
    EXPECT_EQ(formatStatus("⠋", "Section", "", 0, Decoration::Plain), " ⠋ Section");
    EXPECT_EQ(formatStatus("⠋", "HTML", "Parsing", 4, Decoration::Plain), " ⠋ HTML: Parsing");
    EXPECT_EQ(formatStatus("⠋", "HTML", "Parsing", 6, Decoration::Plain), " ⠋ HT");
    EXPECT_EQ(formatStatus("⠋", "HTML", "Parsing", 9, Decoration::Plain), " ⠋ HTML");
    EXPECT_EQ(
        formatStatus("⠋", "HTML", "Parsing", 0, Decoration::Terminal), " \033[96m⠋\033[0m \033[1mHTML: \033[0mParsing"
    );
}

}  // namespace
}  // namespace vibe::testing
