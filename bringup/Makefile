# Build, flash and watch one of the test firmwares, each a folder here:
#   make build T=board
#   make flash T=board
#   make log T=board      resets the board and shows its log until the RESULT line
#                         WAIT=300 gives a long test more than 15 seconds
IDF_PATH ?= $(HOME)/esp/esp-idf
PORT ?= /dev/ttyACM0
WAIT ?= 15
SHELL := /bin/bash

export IDF_PATH
export IDF_CCACHE_ENABLE = 1
export SDKCONFIG_DEFAULTS = $(CURDIR)/sdkconfig.common

# Loading IDF takes a few seconds: skip it when the shell already has it.
IDF_ENV = { command -v idf.py || . $(IDF_PATH)/export.sh; } > /dev/null

.PHONY: build flash log check

build: check
	$(IDF_ENV) && idf.py -C $(T) build

flash: check
	$(IDF_ENV) && idf.py -C $(T) -p $(PORT) flash

log: check
	$(IDF_ENV) && python log.py $(PORT) $(WAIT)

check:
	@test -n "$(T)" -a -f "$(T)/CMakeLists.txt" || { echo "T must name a test folder: make build T=board" >&2; exit 2; }
