// Host test for matter/main/fan_logic.c:
//   gcc -Wall -Wextra -Werror -I../matter/main ../matter/main/fan_logic.c test_fan_logic.c -o test_fan_logic
#include <stdio.h>

#include "fan_logic.h"

static int s_fails;

static void check(int ok, const char *what)
{
    printf("%-52s %s\n", what, ok ? "PASS" : "FAIL");
    s_fails += !ok;
}

int main(void)
{
    // Percent to speed, nearest of 33/66/100.
    check(hbfan_speed_from_percent(0) == HBFAN_OFF, "0% -> off");
    check(hbfan_speed_from_percent(1) == HBFAN_LOW, "1% -> low");
    check(hbfan_speed_from_percent(33) == HBFAN_LOW, "33% -> low");
    check(hbfan_speed_from_percent(49) == HBFAN_LOW, "49% -> low");
    check(hbfan_speed_from_percent(50) == HBFAN_MED, "50% -> medium");
    check(hbfan_speed_from_percent(66) == HBFAN_MED, "66% -> medium");
    check(hbfan_speed_from_percent(70) == HBFAN_MED, "70% (Home 'two thirds' drag) -> medium");
    check(hbfan_speed_from_percent(83) == HBFAN_MED, "83% -> medium");
    check(hbfan_speed_from_percent(84) == HBFAN_HIGH, "84% -> high");
    check(hbfan_speed_from_percent(100) == HBFAN_HIGH, "100% -> high");

    // Reported percent round-trips to the same speed.
    for (int s = HBFAN_OFF; s <= HBFAN_HIGH; s++) {
        char what[64];
        snprintf(what, sizeof(what), "speed %d -> %u%% -> speed %d", s, hbfan_percent_for_speed((hbfan_speed_t)s), s);
        check(hbfan_speed_from_percent(hbfan_percent_for_speed((hbfan_speed_t)s)) == (hbfan_speed_t)s, what);
    }

    // Resume last speed when turned on as High.
    check(hbfan_resume_speed(HBFAN_HIGH, HBFAN_MED) == HBFAN_MED, "on (High) after medium -> medium");
    check(hbfan_resume_speed(HBFAN_HIGH, HBFAN_LOW) == HBFAN_LOW, "on (High) after low -> low");
    check(hbfan_resume_speed(HBFAN_HIGH, HBFAN_HIGH) == HBFAN_HIGH, "on (High) after high -> high");
    check(hbfan_resume_speed(HBFAN_HIGH, HBFAN_OFF) == HBFAN_HIGH, "on (High), nothing saved -> high");
    check(hbfan_resume_speed(HBFAN_LOW, HBFAN_MED) == HBFAN_LOW, "explicit low is not overridden");

    // Kick-start only from off to low or medium.
    check(hbfan_needs_kick(HBFAN_OFF, HBFAN_LOW), "off -> low kicks");
    check(hbfan_needs_kick(HBFAN_OFF, HBFAN_MED), "off -> medium kicks");
    check(!hbfan_needs_kick(HBFAN_OFF, HBFAN_HIGH), "off -> high does not kick");
    check(!hbfan_needs_kick(HBFAN_HIGH, HBFAN_LOW), "high -> low does not kick");
    check(!hbfan_needs_kick(HBFAN_LOW, HBFAN_OFF), "low -> off does not kick");

    printf("%s\n", s_fails ? "FAILURES" : "all fan logic checks pass");
    return s_fails != 0;
}
