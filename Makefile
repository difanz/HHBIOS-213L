# HHBIOS-213L — DOS .COM modules built with JWasm and Open Watcom C.
# Legacy assembly sources are GB2312: do not convert them to UTF-8.
# See src/README.md for the module layout.
#
# Requires a JWasm built with tools/jwasm-m510.patch applied
# (Baron-von-Riedesel/JWasm, commit 7f6f32e). Stock -Zm is not enough.
# See README.md.
#
#   jwasm -Zm  = MASM 5.x compatibility
#   jwasm -bin = emit raw binary (.COM) for ORG 100H sources

JWASM ?= jwasm
JWFLAGS ?= -q -Zm -bin
SRC := src
BUILD := build
CPU ?= 8086
VESA_CPU := $(if $(filter 8086,$(CPU)),386,$(CPU))

SOURCE_DIRS := $(shell find $(SRC) -type d | LC_ALL=C sort)
ASMS := $(foreach dir,$(SOURCE_DIRS),$(wildcard $(dir)/*.ASM))
INCS := $(foreach dir,$(SOURCE_DIRS),$(wildcard $(dir)/*.INC $(dir)/*.inc))
COMS := $(addprefix $(BUILD)/,$(notdir $(ASMS:.ASM=.COM)))
ASM_INCLUDES := $(addprefix -I,$(SOURCE_DIRS))
VESA := $(SRC)/video/vesa
COMMON_C := $(wildcard $(SRC)/common/*.[ch])
# Every Open Watcom build shares these scripts.
BUILD_SCRIPTS := tools/watcom-env.sh tools/source-tree.sh tools/cpu-target.sh
PRINT_READERS := $(addprefix $(BUILD)/,READ24.COM READ32.COM READ40.COM)
vpath %.ASM $(SOURCE_DIRS)

.PHONY: all clean check check-encoding setup variants qa-smoke qa-test qa-dos qa-application qa-all qa-mutate
QA_PYTHON ?= python3

all: $(COMS) $(BUILD)/VESA.COM $(PRINT_READERS) $(BUILD)/README

$(BUILD)/README: docs/README.DOS | $(BUILD)
	iconv -f UTF-8 -t GB2312 "$<" > "$@.tmp"
	sed 's/$$/\r/' "$@.tmp" > "$@"
	printf '\032' >> "$@"
	rm -f "$@.tmp"

# Optional 8086 installer using Open Watcom UI. See src/setup/README.md.
# WATCOM and WATCOM_SOURCE are supplied by the developer.
setup:
	bash tools/build-setup.sh --output "$(BUILD)/SETUP.EXE"

$(BUILD)/VESA.COM: $(wildcard $(VESA)/*) $(COMMON_C) $(INCS) tools/build-vesa.sh $(BUILD_SCRIPTS) $(BUILD)/.cpu-$(CPU) | $(BUILD)
	JWASM="$(JWASM)" bash tools/build-vesa.sh "$@" "$(SRC)" "$(VESA_CPU)"

# Changing CPU in an existing output directory must rebuild mixed modules.
$(BUILD)/.cpu-$(CPU): | $(BUILD)
	@bash tools/cpu-target.sh "$(CPU)"
	rm -f $(BUILD)/.cpu-*
	touch $@

variants:
	@set -e; for cpu in 8086 386 586; do \
		$(MAKE) all CPU=$$cpu BUILD=$(BUILD)/$$cpu; \
	done

$(BUILD):
	mkdir -p $(BUILD)

# R16.COM is the stub with READ3..READ6 appended (R16 /S).
$(BUILD)/R16.COM: $(SRC)/font/R16.ASM $(BUILD)/READ3.COM $(BUILD)/READ4.COM $(BUILD)/READ5.COM $(BUILD)/READ6.COM | $(BUILD)
	env -u JWASM "$(JWASM)" $(JWFLAGS) $(ASM_INCLUDES) -Fo$(BUILD)/R16.stub -Fw$(BUILD)/R16.err $<
	rm -f $(BUILD)/R16.err
	python3 tools/joinr16.py $(BUILD)/R16.stub $(BUILD)/READ3.COM $(BUILD)/READ4.COM $(BUILD)/READ5.COM $(BUILD)/READ6.COM $@

$(BUILD)/%.COM: %.ASM $(INCS) | $(BUILD)
	env -u JWASM "$(JWASM)" $(JWFLAGS) $(ASM_INCLUDES) -Fo$@ -Fw$(BUILD)/$*.err $<
	rm -f $(BUILD)/$*.err

$(addprefix $(BUILD)/,VGA.COM EGA.COM HGA.COM CKBD.COM): $(BUILD)/%.COM: %.ASM $(INCS) $(COMMON_C) tools/build-module.sh $(BUILD_SCRIPTS) $(BUILD)/.cpu-$(CPU) | $(BUILD)
	JWASM="$(JWASM)" bash tools/build-module.sh "$<" "$@" "$(SRC)" "$(CPU)"

# A CGA machine may be an 8088, so these have no faster variant.
$(addprefix $(BUILD)/,CGA11.COM CGA16.COM): $(BUILD)/%.COM: %.ASM $(INCS) $(SRC)/video/cga_text.c $(SRC)/video/cga_text.h tools/build-module.sh $(BUILD_SCRIPTS) | $(BUILD)
	JWASM="$(JWASM)" bash tools/build-module.sh "$<" "$@" "$(SRC)" 8086

$(BUILD)/CKBD.COM: $(SRC)/input/pinyin.c $(SRC)/input/pinyin.h

$(PRINT_READERS): $(SRC)/font/print_font.c $(SRC)/font/print_font.asm $(SRC)/font/bitmap.c $(SRC)/font/bitmap.h $(SRC)/common/font_file.c $(SRC)/common/font_file.h tools/build-print-reader.sh $(BUILD_SCRIPTS) | $(BUILD)
	JWASM="$(JWASM)" bash tools/build-print-reader.sh "$(patsubst READ%.COM,%,$(@F))" "$@" "$(SRC)"

# Confirm every assembly and mixed-language module produced a non-empty COM.
check: all check-encoding
	@bash tools/check-coms.sh "$(SRC)" "$(BUILD)"
	@for module in $(BUILD)/VESA.COM $(PRINT_READERS); do test -s "$$module" || exit 1; done

# Strict GB2312 and CRLF for .ASM/.INC, UTF-8 and LF for the rest.
check-encoding:
	python3 tools/check-encoding.py

clean:
	rm -rf $(BUILD)

# Fast production-assembly contracts. No network or GUI dependency.
qa-test:
	"$(QA_PYTHON)" qa/run.py unit

# Explicit DOSBox layer: required tools must be configured, never skipped.
qa-dos:
	"$(QA_PYTHON)" qa/run.py dos

qa-application:
	"$(QA_PYTHON)" qa/run.py application

qa-all:
	"$(QA_PYTHON)" qa/run.py all

qa-mutate:
	"$(QA_PYTHON)" qa/mutate.py

qa-smoke:
	"$(QA_PYTHON)" qa/run.py dos -k mixed_frames
