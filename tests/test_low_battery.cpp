// A companion running low on battery is said once at 15%, again at 5%, and
// not again until it has been charged.

#include "test_support.hpp"
#include "util/low_battery.hpp"

using namespace ds;

namespace {

BatteryReading at(int percent, bool charging = false) { return BatteryReading{true, percent, charging}; }

void test_said_at_fifteen_then_five() {
    LowBatteryWatch watch;
    CHECK(!watch.update(at(40)));
    CHECK(!watch.update(at(16)));
    CHECK(watch.update(at(15)));
    CHECK(!watch.update(at(15)));
    CHECK(!watch.update(at(9)));
    CHECK(watch.update(at(5)));
    CHECK(!watch.update(at(3)));
    CHECK(!watch.update(at(1)));
}

void test_joining_already_very_low_says_it_once() {
    LowBatteryWatch watch;
    CHECK(watch.update(at(4)));
    CHECK(!watch.update(at(4)));
    CHECK(!watch.update(at(2)));
}

void test_charging_starts_it_over() {
    LowBatteryWatch watch;
    CHECK(watch.update(at(12)));
    // On the charger: nothing, however low.
    CHECK(!watch.update(at(12, true)));
    CHECK(!watch.update(at(4, true)));
    // Off it again, still low: said again.
    CHECK(watch.update(at(12)));
}

void test_a_small_wobble_is_not_said_twice() {
    LowBatteryWatch watch;
    CHECK(watch.update(at(15)));
    CHECK(!watch.update(at(17)));
    CHECK(!watch.update(at(15)));
    // Back past 20 -- charged, as far as it can tell -- and down again.
    CHECK(!watch.update(at(21)));
    CHECK(watch.update(at(15)));
}

void test_no_battery_says_nothing() {
    LowBatteryWatch watch;
    CHECK(!watch.update(BatteryReading{}));
    BatteryReading none;
    none.percent = 0;
    CHECK(!watch.update(none));
}

}  // namespace

int main() {
    test_said_at_fifteen_then_five();
    test_joining_already_very_low_says_it_once();
    test_charging_starts_it_over();
    test_a_small_wobble_is_not_said_twice();
    test_no_battery_says_nothing();
    return test::finish("low-battery");
}
