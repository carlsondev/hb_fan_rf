#include "fan_logic.h"

hbfan_speed_t hbfan_speed_from_percent(uint8_t percent)
{
    if (percent == 0) {
        return HBFAN_OFF;
    }
    if (percent <= 49) {
        return HBFAN_LOW;
    }
    if (percent <= 83) {
        return HBFAN_MED;
    }
    return HBFAN_HIGH;
}

uint8_t hbfan_percent_for_speed(hbfan_speed_t speed)
{
    switch (speed) {
    case HBFAN_LOW: return 33;
    case HBFAN_MED: return 66;
    case HBFAN_HIGH: return 100;
    default: return 0;
    }
}

hbfan_speed_t hbfan_resume_speed(hbfan_speed_t requested, hbfan_speed_t last_on)
{
    if (requested == HBFAN_HIGH && (last_on == HBFAN_LOW || last_on == HBFAN_MED)) {
        return last_on;
    }
    return requested;
}

bool hbfan_needs_kick(hbfan_speed_t sent, hbfan_speed_t target)
{
    return sent == HBFAN_OFF && (target == HBFAN_LOW || target == HBFAN_MED);
}
