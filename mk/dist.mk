# SPDX-License-Identifier: MIT
# Copyright (c) 2026 W98E1KE contributors
#
# dist.mk - the kit, the build container and the version check
# (docs/build.md), included by the root Makefile:
#
#   make kit            build/kit/W98E1KE/ and build/w98e1ke-<label>.zip
#   make docker         make, make test and make kit in the build container
#   make check-version  tools/gen/check_version.py (part of make test)

kit: all tools
	sh install/kit.sh

docker:
	sh tools/docker-build.sh

check-version:
	python3 -I tools/gen/check_version.py

TEST_DEPS += check-version

.PHONY: kit docker check-version
