/* SPDX-License-Identifier: MIT */
/* Copyright (c) 2026 W98E1KE contributors */
/*
 * version.h - the one place the version is kept (docs/build.md "The version").
 * The driver's version resource and log take it from here. The INF, the
 * user documents and RELEASE-NOTES.md keep copies that
 * tools/gen/check_version.py checks.
 */
#ifndef E1K_VERSION_H
#define E1K_VERSION_H

#define E1K_NAME_STR      "W98E1KE"
#define E1K_VERSION_MAJOR 0
#define E1K_VERSION_MINOR 5
#define E1K_VERSION_PATCH 0
#define E1K_VERSION_STR   "0.5.0"

/* "-dev.<time>.g<hash>" for development builds, empty for releases
 * (set by the Makefile from E1K_BUILD) */
#ifndef E1K_BUILD_STR
#define E1K_BUILD_STR ""
#endif

#endif
