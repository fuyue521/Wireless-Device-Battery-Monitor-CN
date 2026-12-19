# Builds WirelessBattery.exe with MinGW-w64 (MSYS2 MINGW64/UCRT64 shell, or any mingw g++ on PATH).
CXX      ?= g++
WINDRES  ?= windres
CXXFLAGS ?= -std=c++17 -Os -Wall -Wno-missing-field-initializers -ffunction-sections -fdata-sections \
            -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00
LDFLAGS  ?= -municode -mwindows -static -s -Wl,--gc-sections
LIBS     := -lhid -lsetupapi -lcfgmgr32 -lole32 -loleaut32 -lcomctl32 -lgdi32 -lruntimeobject -lws2_32 -lwinhttp -lversion

SRC := $(wildcard src/*.cpp) $(wildcard src/drivers/*.cpp)
OBJ := $(patsubst src/%.cpp,build/%.o,$(SRC)) build/app_res.o

WirelessBattery.exe: $(OBJ)
	$(CXX) $(LDFLAGS) $^ -o $@ $(LIBS)

build/%.o: src/%.cpp $(wildcard src/*.h src/drivers/*.h)
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -municode -c $< -o $@

# Every lang/*.txt is a built-in UI language: joined into one resource, each after an "@file <name>" line.
build/languages.txt: $(wildcard lang/*.txt)
	@mkdir -p build
	@printf '' > $@; for f in $^; do printf '@file %s\n' "$$(basename $$f .txt)" >> $@; cat "$$f" >> $@; printf '\n' >> $@; done

build/app_res.o: res/app.rc res/app.manifest res/app.ico res/app_light.ico build/languages.txt
	@mkdir -p build
	$(WINDRES) -i $< -o $@ --include-dir res --include-dir build

clean:
	rm -rf build WirelessBattery.exe

# ---- Unit tests ---------------------------------------------------------------------------
# Every runnable test is tests/<name>.cpp plus the optional sources in <name>_SOURCES.
# TEST_NAMES is checked against tests/*_test.cpp at parse time; linux_hid_test is skipped
# because it needs the Linux shim in src/linux. Test builds and runs use TEST_JOBS parallel jobs.
NPROC := $(shell nproc 2>/dev/null || echo 2)
TEST_JOBS ?= $(NPROC)

TEST_NAMES := \
    astro_driver_test \
    steelseries_mouse_test \
    rapoo_protocol_test \
    rapoo_driver_test \
    ninjutso_driver_test \
    cherry_driver_test \
    atk_keyboard_driver_test \
    ninjutso_cable_test \
    machenike_driver_test \
    niceboy_driver_test \
    alienware_driver_test \
    mchose_modern_driver_test \
    mchose_glw_driver_test \
    vaxee_driver_test \
    finalmouse_driver_test \
    keychron_driver_test \
    hyperx_haste_driver_test \
    galaxy_buds_protocol_test \
    logitech_g435_0adf_test \
    xenta_protocol_test \
    labels_test \
    brands_test \
    arbiter_driver_test \
    dareu_driver_test \
    semico_driver_test \
    steelseries_driver_test \
    kysona_driver_test \
    pmo_wave75_driver_test \
    widget_leftend_test \
    reconcile_test \
    poll_context_test \
    akko_driver_test \
    ajazz_ak992_driver_test \
    ajazz_aula_receivers_driver_test \
    aula_driver_test \
    mchose_a5_driver_test \
    mchose_v9pro_driver_test \
    mchose_v9turbo_driver_test \
    xiberia_driver_test \
    crociris_driver_test \
    hecate_mojhon_driver_test \
    dexp_driver_test \
    raigor_driver_test \
    darkrim_driver_test \
    solakaka_driver_test \
    scyrox_driver_test \
    ml903_nearlink_driver_test \
    pressplay_icarus_driver_test

TEST_FILES := $(patsubst tests/%.cpp,%,$(filter-out tests/linux_hid_test.cpp,$(wildcard tests/*_test.cpp)))
ifneq ($(sort $(TEST_NAMES)),$(sort $(TEST_FILES)))
$(error tests/ and Makefile TEST_NAMES disagree: add the missing test to TEST_NAMES and README test count)
endif

TEST_BINS := $(addprefix build/,$(addsuffix .exe,$(TEST_NAMES)))

astro_driver_test_SOURCES := src/drivers/astro.cpp
steelseries_mouse_test_SOURCES := src/drivers/steelseries.cpp
rapoo_driver_test_SOURCES := src/drivers/rapoo.cpp
ninjutso_driver_test_SOURCES := src/drivers/ninjutso.cpp
cherry_driver_test_SOURCES := src/drivers/cherry.cpp
atk_keyboard_driver_test_SOURCES := src/drivers/atk_keyboard.cpp
ninjutso_cable_test_SOURCES := src/drivers/ninjutso.cpp
machenike_driver_test_SOURCES := src/drivers/machenike.cpp
niceboy_driver_test_SOURCES := src/drivers/niceboy.cpp
alienware_driver_test_SOURCES := src/drivers/alienware.cpp
mchose_modern_driver_test_SOURCES := src/drivers/mchose_modern.cpp
mchose_glw_driver_test_SOURCES := src/drivers/mchose_glw.cpp
vaxee_driver_test_SOURCES := src/drivers/vaxee.cpp
finalmouse_driver_test_SOURCES := src/drivers/finalmouse.cpp
keychron_driver_test_SOURCES := src/drivers/keychron.cpp
hyperx_haste_driver_test_SOURCES := src/drivers/hyperx.cpp
xenta_protocol_test_SOURCES := src/drivers/xenta_protocol.cpp
labels_test_SOURCES := src/labels.cpp
brands_test_SOURCES := src/brands.cpp
arbiter_driver_test_SOURCES := src/drivers/arbiter.cpp src/drivers/lamzu.cpp
dareu_driver_test_SOURCES := src/drivers/dareu.cpp
semico_driver_test_SOURCES := src/drivers/semico.cpp
steelseries_driver_test_SOURCES := src/drivers/steelseries.cpp
kysona_driver_test_SOURCES := src/drivers/kysona.cpp
pmo_wave75_driver_test_SOURCES := src/drivers/pmo_wave75.cpp
widget_leftend_test_SOURCES := src/widget_leftend.cpp
reconcile_test_SOURCES := src/identity.cpp src/reconcile.cpp
akko_driver_test_SOURCES := src/drivers/akko.cpp
ajazz_ak992_driver_test_SOURCES := src/drivers/ajazz_ak992.cpp
ajazz_aula_receivers_driver_test_SOURCES := src/drivers/ajazz_aula_receivers.cpp
aula_driver_test_SOURCES := src/drivers/aula_headset.cpp src/drivers/aula_mouse.cpp
mchose_a5_driver_test_SOURCES := src/drivers/mchose_a5.cpp
mchose_v9pro_driver_test_SOURCES := src/drivers/mchose_v9pro.cpp
mchose_v9turbo_driver_test_SOURCES := src/drivers/mchose_v9turbo.cpp
xiberia_driver_test_SOURCES := src/drivers/xiberia.cpp
crociris_driver_test_SOURCES := src/drivers/crociris.cpp
hecate_mojhon_driver_test_SOURCES := src/drivers/hecate_mojhon.cpp
dexp_driver_test_SOURCES := src/drivers/dexp.cpp
raigor_driver_test_SOURCES := src/drivers/raigor.cpp
darkrim_driver_test_SOURCES := src/drivers/darkrim.cpp
solakaka_driver_test_SOURCES := src/drivers/solakaka.cpp
scyrox_driver_test_SOURCES := src/drivers/scyrox.cpp
ml903_nearlink_driver_test_SOURCES := src/drivers/ml903_nearlink.cpp
pressplay_icarus_driver_test_SOURCES := src/drivers/pressplay_icarus.cpp

# Tests that do not need the Win32 CXXFLAGS keep their original standalone flags.
rapoo_protocol_test_CXXFLAGS := -std=c++17 -O2 -Wall
galaxy_buds_protocol_test_CXXFLAGS := -std=c++17 -O2 -Wall
logitech_g435_0adf_test_CXXFLAGS := -std=c++17 -O2 -Wall
xenta_protocol_test_CXXFLAGS := -std=c++17 -O2 -Wall
labels_test_CXXFLAGS := -std=c++17 -O2 -Wall
widget_leftend_test_CXXFLAGS := -std=c++17 -O2 -Wall
$(foreach t,$(TEST_NAMES),$(eval $(t)_CXXFLAGS ?= $(CXXFLAGS)))

define TEST_RULE
build/$(1).exe: tests/$(1).cpp $$($(1)_SOURCES)
	$$(CXX) $$($(1)_CXXFLAGS) -Isrc $$^ -o $$@
endef
$(foreach t,$(TEST_NAMES),$(eval $(call TEST_RULE,$(t))))

test-build: $(TEST_BINS)

test:
	@mkdir -p build
	@rm -f build/*_test.exe build/*_test.exe.log
	@$(MAKE) --no-print-directory -j$(TEST_JOBS) test-build
	@printf '%s\n' $(TEST_BINS) | xargs -P $(TEST_JOBS) -n 1 sh -c 'log="$$1.log"; if "$$1" >"$$log" 2>&1; then rm -f "$$log"; echo "PASS $$(basename "$$1" .exe)"; else echo "FAIL $$(basename "$$1" .exe)"; cat "$$log"; exit 1; fi' sh
	@echo "test: $(words $(TEST_NAMES)) tests passed"

.PHONY: clean test test-build