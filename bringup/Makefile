# Build, flash and watch one of the test firmwares, each a folder here:
#   make build T=board
#   make flash T=board    MODE=signal, only for ble-keyboard: shows how strongly it is heard
#   make log T=board      resets the board and shows its log until the RESULT line
#                         WAIT=300 gives a long test more than 15 seconds
#   make serial           measures the Type-C port, after make flash T=serial
#                         ARGS=--damage tests its checker instead
#   make wifi             measures the Wi-Fi, after make flash T=wifi; ARGS=--damage too
#   make together         measures it with the card, the video and a Bluetooth keyboard in use, after
#                         make flash T=radio-together; ARGS=8 gives each case 8 s only
#   make together-keyboard   what a connected keyboard costs the Wi-Fi, after make flash
#                         T=radio-together; ARGS=8 as above
#   make eth              measures the Ethernet, over a cable to the Raspberry Pi, after make flash
#                         T=eth; ARGS=--damage too, and ARGS=cable to unplug it and press BOOT
#   make eth-video        measures it with the video in use, after make flash T=eth-video;
#                         ARGS=look shows shapes instead of noise, for the eye
IDF_PATH ?= $(HOME)/esp/esp-idf
PORT ?= /dev/ttyACM0
WAIT ?= 15
# Flashing speed. The fastest tried (2.5a), and it never failed; IDF's own is 460800.
ESPBAUD ?= 3000000
SHELL := /bin/bash

export IDF_PATH
export ESPBAUD
export IDF_CCACHE_ENABLE = 1
export SDKCONFIG_DEFAULTS = $(CURDIR)/sdkconfig.common

# Loading IDF takes a few seconds: skip it when the shell already has it.
IDF_ENV = { command -v idf.py || . $(IDF_PATH)/export.sh; } > /dev/null

# Each mode has its own build folder.
IDF_PY = idf.py -C $(T) $(if $(MODE),-B $(T)/build-$(MODE) -D MODE=$(MODE))

.PHONY: build flash log serial wifi together together-keyboard eth eth-video check

build: check
	$(IDF_ENV) && $(IDF_PY) build

flash: check
	$(IDF_ENV) && $(IDF_PY) -p $(PORT) flash

log: check
	$(IDF_ENV) && python log.py $(PORT) $(WAIT)

serial:
	$(IDF_ENV) && python serial/pc.py $(PORT) $(ARGS)

wifi:
	$(IDF_ENV) && python wifi/pc.py $(PORT) $(ARGS)

together:
	$(IDF_ENV) && python radio-together/measure.py $(PORT) $(ARGS)

together-keyboard:
	$(IDF_ENV) && python radio-together/measure_keyboard.py $(PORT) $(ARGS)

eth:
	$(IDF_ENV) && python eth/measure.py $(PORT) $(ARGS)

eth-video:
	$(IDF_ENV) && python eth-video/measure.py $(PORT) $(ARGS)

check:
	@test -n "$(T)" -a -f "$(T)/CMakeLists.txt" || { echo "T must name a test folder: make build T=board" >&2; exit 2; }
