// Tests the photos' names after the map (MapFileNames, src/photoname11.cpp): ManiaPlanet's $ codes
// left out, characters Windows refuses replaced, the length capped, no name from a name of codes only.
// Exit code 0 = all passed.
#include "photoname11.h"
#include <cstdio>
#include <string>

using namespace tmvs_mp::photoname;

static int g_failed = 0;
#define CHECK(...) \
    do { \
        if (!(__VA_ARGS__)) { \
            printf("FAIL line %d: %s\n", __LINE__, #__VA_ARGS__); \
            g_failed++; \
        } \
    } while (0)

int main() {
    CHECK(stripCodes("$o$fffA03$z-Race") == "A03-Race");
    CHECK(stripCodes("$s$i$w$n$t$g$<$fa0Gold$>en") == "Golden");
    CHECK(stripCodes("$l[http://maniaplanet.com]Link$l Map") == "Link Map");
    CHECK(stripCodes("$h[manialink]Club$h") == "Club");
    CHECK(stripCodes("Cost $$5") == "Cost $5");
    CHECK(stripCodes("Trailing $") == "Trailing ");
    CHECK(stem("$o$fffA03$z-Race", 2026, 12, 4, 19, 12, 5) == "A03-Race 2026-12-04 19-12-05");
    CHECK(stem("Mini: a/b?c*", 2026, 1, 2, 3, 4, 5) == "Mini_ a_b_c_ 2026-01-02 03-04-05");
    CHECK(stem("$o$z", 2026, 1, 2, 3, 4, 5).empty());
    CHECK(stem("  ..  ", 2026, 1, 2, 3, 4, 5).empty());
    const std::string longName(120, 'x');
    CHECK(stem(longName, 2026, 1, 2, 3, 4, 5) == std::string(80, 'x') + " 2026-01-02 03-04-05");
    // A UTF-8 character at the cut stays whole (2-byte characters: 80 bytes end between two of them).
    std::string umlauts;
    for (int i = 0; i < 50; i++) umlauts += "\xC3\xA4";
    const std::string cut = stem("x" + umlauts, 2026, 1, 2, 3, 4, 5);
    CHECK(cut.size() == 79 + 20 && cut.substr(0, 79) == ("x" + umlauts).substr(0, 79));
    printf(g_failed ? "%d FAILED\n" : "all passed\n", g_failed);
    return g_failed ? 1 : 0;
}
