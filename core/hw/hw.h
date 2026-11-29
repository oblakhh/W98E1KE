/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/* hw.h - the families' operation tables, for core/hw.c only
 * (core/design.md section 3). */
#ifndef E1K_HW_HW_H
#define E1K_HW_HW_H

#include "../e1k.h"

extern const struct e1k_hw_ops e1k_ops_82574;
extern const struct e1k_hw_ops e1k_ops_pch2;

/* pch2's attach: its state and table size, no hardware access (BAR0 is
 * not mapped yet) */
int e1k_pch2_attach(struct e1k_hw *hw);
/* pch2's e1k_hw_link_diag */
void pch2_link_diag(struct e1k_hw *hw, const char *why);

#endif
