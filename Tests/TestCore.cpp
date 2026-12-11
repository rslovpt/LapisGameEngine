#include "TestFramework.h"

#include <string_view>

#include "Lapis/Core/Base.h"
#include "Lapis/Core/Memory.h"
#include "Lapis/Core/Parse.h"

using namespace Lapis;

LAPIS_TEST(Core, ParseNumber) {
    float f = 0.0f;
    CHECK(ParseNumber(" 1.5 ", f) && f == 1.5f);
    CHECK(ParseNumber("+2", f) && f == 2.0f);
    CHECK(ParseNumber("-0.25e1", f) && f == -2.5f);
    CHECK(!ParseNumber("1.5abc", f) && f == -2.5f);   // rejected, value unchanged
    CHECK(!ParseNumber("", f));
    CHECK(!ParseNumber("1,5", f));                      // never locale-dependent
    u32 u = 7;
    CHECK(!ParseNumber("-1", u) && u == 7);             // no wrap-around for unsigned
    CHECK(!ParseNumber("99999999999", u) && u == 7);    // out of range
    CHECK(ParseNumberOr<int>("12", 5) == 12);
    CHECK(ParseNumberOr<int>("x", 5) == 5);
}

LAPIS_TEST(Core, TokensAndLines) {
    std::string_view s = "  a bb\tccc ";
    CHECK(NextToken(s) == "a");
    CHECK(NextToken(s) == "bb");
    CHECK(NextToken(s) == "ccc");
    CHECK(NextToken(s).empty());
    CHECK(Trim("\t x y \r\n") == "x y");

    int lines = 0, lastNumber = 0;
    std::string_view last;
    ForEachLine("a\r\nb\n\nc", [&](std::string_view line, int number) { ++lines; last = line; lastNumber = number; return true; });
    CHECK(lines == 4 && last == "c" && lastNumber == 4);
    // Early stop.
    lines = 0;
    CHECK(!ForEachLine("a\nb\nc", [&](std::string_view, int) { return ++lines < 2; }));
    CHECK(lines == 2);
}

LAPIS_TEST(Core, ScopeGuardAndNoDestructor) {
    int calls = 0;
    {
        auto guard = OnScopeExit([&] { ++calls; });
    }
    CHECK(calls == 1);
    {
        auto guard = OnScopeExit([&] { ++calls; });
        guard.Dismiss();
    }
    CHECK(calls == 1);

    struct Counted {
        int* Destroyed;
        ~Counted() { ++*Destroyed; }
    };
    int destroyed = 0;
    {
        NoDestructor<Counted> keep(Counted{&destroyed});
        destroyed = 0;   // the temporary above was destroyed; the held copy must not be
        CHECK(keep->Destroyed == &destroyed);
    }
    CHECK(destroyed == 0);
}
