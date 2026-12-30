# Build, flash and watch one of the test firmwares, each a folder here:
#   make build T=board
#   make flash T=board    MODE=signal, only for ble-keyboard: shows how strongly it is heard
#                         MODE=trial for c6-firmware (build only), then c6-update: a firmware of
#                         the C6 for make together-share. MODE=usual for c6-update puts the usual
#                         one back, and MODE=old the one of 2026-12-24, which divides the radio's
#                         time (only on the Raspberry Pi: c6-firmware/build-old isn't in git)
#   make log T=board      resets the board and shows its log until the RESULT line
#                         WAIT=300 gives a long test more than 15 seconds
#   make serial           measures the Type-C port, after make flash T=serial
#                         ARGS=--damage tests its checker instead
#   make wifi             measures the Wi-Fi, after make flash T=wifi; ARGS=--damage too
#   make together         measures it with the card, the video and a Bluetooth keyboard in use, after
#                         make flash T=radio-together; ARGS=8 gives each case 8 s only
#   make together-keyboard   what a connected keyboard costs the Wi-Fi, after make flash
#                         T=radio-together; ARGS=8 as above
#   make together-share   the same with the C6's radio shared in other ways, with its trial firmware
#   make together-typing  typing during Wi-Fi transfers without the C6's slices, with the same
#                         trial firmware: no key may get lost
#   make together-video   the video's margin while the Wi-Fi is busy, after make flash
#                         T=radio-together MODE=alone, which needs no keyboard; MODE=alone-core0
#                         and so on for what radio-together/tries has; ARGS=long for 5 minutes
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

# Fails if another session holds the board.
BOARD_CHECK = @../scripts/board-lock.sh check

# Each mode has its own build folder, with its own sdkconfig.
IDF_PY = idf.py -C $(T) $(if $(MODE),-B $(T)/build-$(MODE) -D MODE=$(MODE) \
	-D SDKCONFIG=$(CURDIR)/$(T)/build-$(MODE)/sdkconfig)

.PHONY: build flash log serial wifi together together-keyboard together-share together-typing together-video \
	eth eth-video check

build: check
	$(IDF_ENV) && $(IDF_PY) build

flash: build
	$(BOARD_CHECK)
	$(IDF_ENV) && $(IDF_PY) -p $(PORT) flash

log: check
	$(BOARD_CHECK)
	$(IDF_ENV) && python log.py $(PORT) $(WAIT)

serial:
	$(BOARD_CHECK)
	$(IDF_ENV) && python serial/pc.py $(PORT) $(ARGS)

wifi:
	$(BOARD_CHECK)
	$(IDF_ENV) && python wifi/pc.py $(PORT) $(ARGS)

together:
	$(BOARD_CHECK)
	$(IDF_ENV) && python radio-together/measure.py $(PORT) $(ARGS)

together-keyboard:
	$(BOARD_CHECK)
	$(IDF_ENV) && python radio-together/measure_keyboard.py $(PORT) $(ARGS)

together-share:
	$(BOARD_CHECK)
	$(IDF_ENV) && python radio-together/measure_share.py $(PORT) $(ARGS)

together-typing:
	$(BOARD_CHECK)
	$(IDF_ENV) && python radio-together/measure_typing.py $(PORT) $(ARGS)

together-video:
	$(BOARD_CHECK)
	$(IDF_ENV) && python radio-together/measure_video.py $(PORT) $(ARGS)

eth:
	$(BOARD_CHECK)
	$(IDF_ENV) && python eth/measure.py $(PORT) $(ARGS)

eth-video:
	$(BOARD_CHECK)
	$(IDF_ENV) && python eth-video/measure.py $(PORT) $(ARGS)

check:
	@test -n "$(T)" -a -f "$(T)/CMakeLists.txt" || { echo "T must name a test folder: make build T=board" >&2; exit 2; }
