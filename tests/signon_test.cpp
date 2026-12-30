#include "../src/signon.h"
#include <stdio.h>
#include <string>
#include <vector>

static int failed = 0;
#define CHECK(x) do { if (!(x)) { printf("line %d: %s\n", __LINE__, #x); ++failed; } } while (0)
using signon::Verdict;

int main() {
    using signon::isGoto;
    using signon::isJoin;
    CHECK(isJoin("joingame"));
    CHECK(isJoin("  \"JoinTeam\" 3 1"));
    CHECK(isJoin("/**/jointeam 2 1"));
    CHECK(!isJoin("say hello"));
    CHECK(!isJoin("join"));
    CHECK(!isJoin(""));
    CHECK(!isJoin(nullptr));
    CHECK(isGoto("spec_goto 1 2 3 0 0"));
    CHECK(isGoto("\"Spec_GoTo\" 1 2 3 0 0"));
    CHECK(!isGoto("spec_mode 6"));
    CHECK(!isGoto("spec"));
    CHECK(!isGoto(nullptr));

    std::vector<std::string> ran;
    auto run = [&](const char* c) { ran.push_back(c); };
    using List = std::vector<std::string>;

    signon::Gate gate;
    CHECK(gate.check("jointeam 3 1") == Verdict::Run); // plugin loaded mid-game

    // The exploit: position and team before any movement, before or after FULL.
    for (int state = 2; state < 6; ++state) gate.signon(state);
    CHECK(gate.check("joingame") == Verdict::Hold);
    CHECK(gate.check("spec_goto -1470 -2262 -319 0 0") == Verdict::Drop);
    gate.moved(); // not confirmed yet
    gate.release(run);
    gate.ready();
    CHECK(gate.check("jointeam 3 1") == Verdict::Hold);
    CHECK(gate.check("spec_goto -1470 -2262 -319 0 0") == Verdict::Hold); // reported once
    CHECK(gate.check("say hi") == Verdict::Run);
    gate.release(run);
    CHECK(ran.empty());
    gate.moved();
    gate.release(run);
    CHECK((ran == List{"joingame", "jointeam 3 1"}));
    gate.release(run);
    CHECK(ran.size() == 2);
    CHECK(gate.check("jointeam 2 1") == Verdict::Run);

    // Later, while dead or spectating: a movement has to come between the two.
    ran.clear();
    CHECK(gate.check("spec_goto 1 2 3 0 0") == Verdict::Run);
    CHECK(gate.check("jointeam 3 1") == Verdict::Hold);
    gate.release(run);
    CHECK(ran.empty());
    gate.moved();
    gate.release(run);
    CHECK((ran == List{"jointeam 3 1"}));

    // Too long or too many: dropped, never run early.
    ran.clear();
    gate.signon(2);
    gate.ready();
    CHECK(gate.check(("jointeam " + std::string(500, '1')).c_str()) == Verdict::Hold);
    for (int i = 0; i < 100; ++i) CHECK(gate.check("joingame") == Verdict::Hold);
    gate.moved();
    gate.release(run);
    CHECK(ran.size() == 4);

    // A new signon forgets the last player's commands, confirmation and movement.
    ran.clear();
    gate.signon(2);
    gate.check("joingame");
    gate.ready();
    gate.moved();
    gate.signon(2);
    gate.release(run);
    CHECK(ran.empty() && gate.waiting());
    gate.moved();
    gate.release(run);
    CHECK(ran.empty() && gate.waiting());
    puts(failed ? "FAILED" : "OK");
    return failed != 0;
}
