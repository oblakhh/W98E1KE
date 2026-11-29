/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * stats.c - the MAC's statistics registers, which clear on read, summed
 * into 64-bit counters (core/design.md "Statistics").
 */
#include "e1k.h"
#include "os.h"

void e1k_stats_update(struct e1k_hw *hw)
{
    struct e1k_stats *s = &hw->stats;

    s->crcerrs += os_rd32(hw, E1K_CRCERRS);
    s->algnerrc += os_rd32(hw, E1K_ALGNERRC);
    s->rxerrc += os_rd32(hw, E1K_RXERRC);
    s->mpc += os_rd32(hw, E1K_MPC);
    s->scc += os_rd32(hw, E1K_SCC);
    s->ecol += os_rd32(hw, E1K_ECOL);
    s->mcc += os_rd32(hw, E1K_MCC);
    s->latecol += os_rd32(hw, E1K_LATECOL);
    s->colc += os_rd32(hw, E1K_COLC);
    s->gprc += os_rd32(hw, E1K_GPRC);
    s->gptc += os_rd32(hw, E1K_GPTC);
    s->rnbc += os_rd32(hw, E1K_RNBC);
    s->ruc += os_rd32(hw, E1K_RUC);
    s->roc += os_rd32(hw, E1K_ROC);
}

void e1k_stats_clear_hw(struct e1k_hw *hw)
{
    struct e1k_stats keep = hw->stats;

    e1k_stats_update(hw);
    hw->stats = keep;
}
