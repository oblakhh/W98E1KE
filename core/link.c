/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * link.c - the link state machine (docs/design.md "Latency and interrupts", core/design.md
 * "Link"): two states, down and up, driven by STATUS.LU as read on a link
 * status change interrupt (LSC) or by the periodic check; speed and duplex
 * from STATUS when up; the family's link_change on every transition.
 */
#include "e1k.h"
#include "os.h"

void e1k_link_decode(u32 status, struct e1k_link *link)
{
    if (!(status & E1K_STATUS_LU)) {
        link->up = 0;
        link->speed = 0;
        link->full_duplex = 0;
        return;
    }
    link->up = 1;
    switch ((status & E1K_STATUS_SPEED_MASK) >> E1K_STATUS_SPEED_SHIFT) {
    case 0: link->speed = 10; break;
    case 1: link->speed = 100; break;
    default: link->speed = 1000; break;
    }
    link->full_duplex = (status & E1K_STATUS_FD) != 0;
}

int e1k_link_update(struct e1k_hw *hw)
{
    struct e1k_link now;
    u32 status = os_rd32(hw, E1K_STATUS);

    e1k_link_decode(status, &now);
    if (now.up == hw->link.up &&
        (!now.up || (now.speed == hw->link.speed && now.full_duplex == hw->link.full_duplex))) {
        /* the family's link-up work did not finish last time (a bounded
         * wait ran out, core/design.md "Link"): again now */
        if (hw->link_work_pending && now.up)
            hw->ops->link_change(hw);
        return E1K_LINK_NO_CHANGE;
    }
    hw->link = now;
    hw->link_work_pending = 0;
    hw->ops->link_change(hw);
    if (now.up) {
        /* hw->link: the family may have corrected it (pch2 after a link by
         * parallel detection) */
        os_log('I', "link up, %u Mbit/s, %s duplex (STATUS %08x)", hw->link.speed,
               hw->link.full_duplex ? "full" : "half", status);
        return E1K_LINK_WENT_UP;
    }
    os_log('I', "link down (STATUS %08x)", status);
    return E1K_LINK_WENT_DOWN;
}
