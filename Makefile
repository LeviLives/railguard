# RailGuard build.
#   make test            everything that runs on a PC (unit, fuzz, model, system)
#   make sim             build the simulator (BOARD=refcard or nucleo_loopback)
#   make firmware        cross-compile for the NUCLEO-F446RE
#   make firmware-check  inspect the firmware image (vector table, memory map)
#   make flash           program the board over ST-Link
#   make hil PORT=/dev/cu.usbmodemXXXX   run the validation suite on the real board
#   make rehearse        run the hardware test path against a real-time simulator (no board needed)

BOARD    ?= refcard
FW_BOARD ?= nucleo_loopback
BUILD    := build
PYTHON   ?= python3

CORE_SRC := core/seq.c core/telem.c core/fan.c core/ring.c core/fmt.c core/cmd.c core/app.c
CORE_HDR := $(wildcard core/*.h)

# ---- host -------------------------------------------------------------------
HOST_CC     ?= cc
HOST_CFLAGS := -std=c11 -O1 -g -Wall -Wextra -Werror -Wshadow -Wundef \
               -fsanitize=address,undefined -fno-omit-frame-pointer -Icore -Iport/sim
SIM_SRC     := port/sim/hal_sim.c
UNIT_SRC    := $(wildcard tests/unit/*.c)
HOST        := $(BUILD)/host

.PHONY: all test unit model system sim firmware firmware-check flash hil rehearse clean

all: test firmware firmware-check

sim: $(HOST)/sim-$(BOARD)

$(HOST)/sim-%: $(CORE_SRC) $(SIM_SRC) port/sim/main_sim.c boards/%.c $(CORE_HDR) port/sim/hal_sim.h
	@mkdir -p $(HOST)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ $(CORE_SRC) $(SIM_SRC) port/sim/main_sim.c boards/$*.c

$(HOST)/unit_tests: $(CORE_SRC) $(SIM_SRC) $(UNIT_SRC) boards/refcard.c $(CORE_HDR) tests/unit/test.h
	@mkdir -p $(HOST)
	$(HOST_CC) $(HOST_CFLAGS) -Itests/unit -o $@ $(CORE_SRC) $(SIM_SRC) $(UNIT_SRC) boards/refcard.c

# The sequencer alone, driven tick by tick from a script (see tests/model).
$(HOST)/seq_lockstep: core/seq.c tests/model/lockstep_main.c $(CORE_HDR)
	@mkdir -p $(HOST)
	$(HOST_CC) $(HOST_CFLAGS) -o $@ core/seq.c tests/model/lockstep_main.c

# Deliberately broken sequencers, to prove the model test can fail.
$(HOST)/seq_lockstep_m%: core/seq.c tests/model/lockstep_main.c $(CORE_HDR)
	@mkdir -p $(HOST)
	$(HOST_CC) $(HOST_CFLAGS) -DRG_MUTATION=$* -o $@ core/seq.c tests/model/lockstep_main.c

MUTANTS := $(HOST)/seq_lockstep_m1 $(HOST)/seq_lockstep_m2 $(HOST)/seq_lockstep_m3 $(HOST)/seq_lockstep_m4

unit: $(HOST)/unit_tests
	$(HOST)/unit_tests

model: $(HOST)/seq_lockstep $(MUTANTS)
	$(PYTHON) -m pytest -q tests/model

system: $(HOST)/sim-refcard $(HOST)/sim-nucleo_loopback
	$(PYTHON) -m pytest -q tests/system --target sim --board refcard
	$(PYTHON) -m pytest -q tests/system --target sim --board nucleo_loopback

test: unit model system

# ---- firmware ---------------------------------------------------------------
# Uses arm-none-eabi-gcc from PATH, or the copy bundled with STM32CubeIDE on macOS.
CUBE_GCC   := $(lastword $(sort $(wildcard /Applications/STM32CubeIDE.app/Contents/Eclipse/plugins/com.st.stm32cube.ide.mcu.externaltools.gnu-tools-for-stm32.*/tools/bin)))
ARM_PREFIX ?= $(if $(shell command -v arm-none-eabi-gcc 2>/dev/null),arm-none-eabi-,$(if $(CUBE_GCC),$(CUBE_GCC)/arm-none-eabi-,arm-none-eabi-))
ARM_CC     := "$(ARM_PREFIX)gcc"
ARM_SIZE   := "$(ARM_PREFIX)size"
ARM_OBJCOPY := "$(ARM_PREFIX)objcopy"

FW      := $(BUILD)/stm32f446
FW_SRC  := $(CORE_SRC) boards/$(FW_BOARD).c port/stm32f446/startup.c port/stm32f446/hal_stm32.c port/stm32f446/main.c
FW_FLAGS := -mcpu=cortex-m4 -mthumb -mfloat-abi=soft -std=c11 -Os -g \
            -ffunction-sections -fdata-sections -Wall -Wextra -Werror -Wshadow -Wundef \
            -DSTM32F446xx -Icore -Iport/stm32f446 -isystem port/stm32f446/cmsis
FW_LDFLAGS := -T port/stm32f446/linker.ld -nostartfiles --specs=nano.specs --specs=nosys.specs \
              -Wl,--gc-sections -Wl,-Map=$(FW)/railguard.map -Wl,--print-memory-usage

firmware: $(FW)/railguard.elf

$(FW)/railguard.elf: $(FW_SRC) $(CORE_HDR) port/stm32f446/linker.ld
	@mkdir -p $(FW)
	$(ARM_CC) $(FW_FLAGS) $(FW_SRC) $(FW_LDFLAGS) -o $@
	$(ARM_OBJCOPY) -O binary $@ $(FW)/railguard.bin
	$(ARM_SIZE) $@

firmware-check: $(FW)/railguard.elf
	$(PYTHON) tools/check_elf.py $(FW)/railguard.elf

CUBE_PROG := $(lastword $(sort $(wildcard /Applications/STM32CubeIDE.app/Contents/Eclipse/plugins/com.st.stm32cube.ide.mcu.externaltools.cubeprogrammer.*/tools/bin/STM32_Programmer_CLI)))
flash: $(FW)/railguard.elf
	"$(or $(CUBE_PROG),STM32_Programmer_CLI)" -c port=SWD -w $(FW)/railguard.elf -v -rst

hil:
	@test -n "$(PORT)" || (echo "usage: make hil PORT=/dev/cu.usbmodemXXXX" && false)
	$(PYTHON) -m pytest -v tests/system --target hw --port $(PORT)

# The same command line as `make hil --interactive`, but the "board" is the simulator behind a
# pseudo-serial port and a script plays the person at the bench. Finds host-side bugs before bring-up.
rehearse: $(HOST)/sim-nucleo_loopback
	$(PYTHON) tools/hil_rehearsal.py

clean:
	rm -rf $(BUILD) .pytest_cache tests/*/__pycache__ host/railguard/__pycache__
