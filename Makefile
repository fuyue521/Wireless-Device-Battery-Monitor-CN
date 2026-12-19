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

test:
	@mkdir -p build
	@rm -f build/*_test.exe
	$(CXX) $(CXXFLAGS) tests/astro_driver_test.cpp src/drivers/astro.cpp -o build/astro_driver_test.exe
	./build/astro_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/steelseries_mouse_test.cpp src/drivers/steelseries.cpp -o build/steelseries_mouse_test.exe
	./build/steelseries_mouse_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/rapoo_protocol_test.cpp -o build/rapoo_protocol_test.exe
	./build/rapoo_protocol_test.exe
	$(CXX) $(CXXFLAGS) tests/rapoo_driver_test.cpp src/drivers/rapoo.cpp -o build/rapoo_driver_test.exe
	./build/rapoo_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/ninjutso_driver_test.cpp src/drivers/ninjutso.cpp -o build/ninjutso_driver_test.exe
	./build/ninjutso_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/cherry_driver_test.cpp src/drivers/cherry.cpp -o build/cherry_driver_test.exe
	./build/cherry_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/atk_keyboard_driver_test.cpp src/drivers/atk_keyboard.cpp -o build/atk_keyboard_driver_test.exe
	./build/atk_keyboard_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/ninjutso_cable_test.cpp src/drivers/ninjutso.cpp -o build/ninjutso_cable_test.exe
	./build/ninjutso_cable_test.exe
	$(CXX) $(CXXFLAGS) tests/machenike_driver_test.cpp src/drivers/machenike.cpp -o build/machenike_driver_test.exe
	./build/machenike_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/niceboy_driver_test.cpp src/drivers/niceboy.cpp -o build/niceboy_driver_test.exe
	./build/niceboy_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/alienware_driver_test.cpp src/drivers/alienware.cpp -o build/alienware_driver_test.exe
	./build/alienware_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_modern_driver_test.cpp src/drivers/mchose_modern.cpp -o build/mchose_modern_driver_test.exe
	./build/mchose_modern_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_glw_driver_test.cpp src/drivers/mchose_glw.cpp -o build/mchose_glw_driver_test.exe
	./build/mchose_glw_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/vaxee_driver_test.cpp src/drivers/vaxee.cpp -o build/vaxee_driver_test.exe
	./build/vaxee_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/finalmouse_driver_test.cpp src/drivers/finalmouse.cpp -o build/finalmouse_driver_test.exe
	./build/finalmouse_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/keychron_driver_test.cpp src/drivers/keychron.cpp -o build/keychron_driver_test.exe
	./build/keychron_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/hyperx_haste_driver_test.cpp src/drivers/hyperx.cpp -o build/hyperx_haste_driver_test.exe
	./build/hyperx_haste_driver_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/galaxy_buds_protocol_test.cpp -o build/galaxy_buds_protocol_test.exe
	./build/galaxy_buds_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/logitech_g435_0adf_test.cpp -o build/logitech_g435_0adf_test.exe
	./build/logitech_g435_0adf_test.exe
	$(CXX) -std=c++17 -O2 -Wall -Isrc tests/xenta_protocol_test.cpp src/drivers/xenta_protocol.cpp -o build/xenta_protocol_test.exe
	./build/xenta_protocol_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/labels_test.cpp src/labels.cpp -o build/labels_test.exe
	./build/labels_test.exe
	$(CXX) $(CXXFLAGS) tests/brands_test.cpp src/brands.cpp -o build/brands_test.exe
	./build/brands_test.exe
	$(CXX) $(CXXFLAGS) tests/arbiter_driver_test.cpp src/drivers/arbiter.cpp src/drivers/lamzu.cpp -o build/arbiter_driver_test.exe
	./build/arbiter_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/dareu_driver_test.cpp src/drivers/dareu.cpp -o build/dareu_driver_test.exe
	./build/dareu_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/semico_driver_test.cpp src/drivers/semico.cpp -o build/semico_driver_test.exe
	./build/semico_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/steelseries_driver_test.cpp src/drivers/steelseries.cpp -o build/steelseries_driver_test.exe
	./build/steelseries_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/kysona_driver_test.cpp src/drivers/kysona.cpp -o build/kysona_driver_test.exe
	./build/kysona_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/pmo_wave75_driver_test.cpp src/drivers/pmo_wave75.cpp -o build/pmo_wave75_driver_test.exe
	./build/pmo_wave75_driver_test.exe
	$(CXX) -std=c++17 -O2 -Wall tests/widget_leftend_test.cpp src/widget_leftend.cpp -o build/widget_leftend_test.exe
	./build/widget_leftend_test.exe
	$(CXX) $(CXXFLAGS) tests/reconcile_test.cpp src/identity.cpp src/reconcile.cpp -o build/reconcile_test.exe
	./build/reconcile_test.exe
	$(CXX) $(CXXFLAGS) tests/poll_context_test.cpp -o build/poll_context_test.exe
	./build/poll_context_test.exe
	$(CXX) $(CXXFLAGS) tests/akko_driver_test.cpp src/drivers/akko.cpp -o build/akko_driver_test.exe
	./build/akko_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/ajazz_ak992_driver_test.cpp src/drivers/ajazz_ak992.cpp -o build/ajazz_ak992_driver_test.exe
	./build/ajazz_ak992_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/ajazz_aula_receivers_driver_test.cpp src/drivers/ajazz_aula_receivers.cpp -o build/ajazz_aula_receivers_driver_test.exe
	./build/ajazz_aula_receivers_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/aula_driver_test.cpp src/drivers/aula_headset.cpp src/drivers/aula_mouse.cpp -o build/aula_driver_test.exe
	./build/aula_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_a5_driver_test.cpp src/drivers/mchose_a5.cpp -o build/mchose_a5_driver_test.exe
	./build/mchose_a5_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_v9pro_driver_test.cpp src/drivers/mchose_v9pro.cpp -o build/mchose_v9pro_driver_test.exe
	./build/mchose_v9pro_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/mchose_v9turbo_driver_test.cpp src/drivers/mchose_v9turbo.cpp -o build/mchose_v9turbo_driver_test.exe
	./build/mchose_v9turbo_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/xiberia_driver_test.cpp src/drivers/xiberia.cpp -o build/xiberia_driver_test.exe
	./build/xiberia_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/crociris_driver_test.cpp src/drivers/crociris.cpp -o build/crociris_driver_test.exe
	./build/crociris_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/hecate_mojhon_driver_test.cpp src/drivers/hecate_mojhon.cpp -o build/hecate_mojhon_driver_test.exe
	./build/hecate_mojhon_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/dexp_driver_test.cpp src/drivers/dexp.cpp -o build/dexp_driver_test.exe
	./build/dexp_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/raigor_driver_test.cpp src/drivers/raigor.cpp -o build/raigor_driver_test.exe
	./build/raigor_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/darkrim_driver_test.cpp src/drivers/darkrim.cpp -o build/darkrim_driver_test.exe
	./build/darkrim_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/solakaka_driver_test.cpp src/drivers/solakaka.cpp -o build/solakaka_driver_test.exe
	./build/solakaka_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/scyrox_driver_test.cpp src/drivers/scyrox.cpp -o build/scyrox_driver_test.exe
	./build/scyrox_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/ml903_nearlink_driver_test.cpp src/drivers/ml903_nearlink.cpp -o build/ml903_nearlink_driver_test.exe
	./build/ml903_nearlink_driver_test.exe
	$(CXX) $(CXXFLAGS) tests/pressplay_icarus_driver_test.cpp src/drivers/pressplay_icarus.cpp -o build/pressplay_icarus_driver_test.exe
	./build/pressplay_icarus_driver_test.exe
	@# tests/ is the source of truth: the runs above start from an empty build/*_test.exe, so any test
	@# file without a line in this recipe is caught here instead of silently never running. linux_hid
	@# is skipped because it needs the Linux shim in src/linux, which this toolchain does not build.
	@built=$$(cd build && ls *_test.exe 2>/dev/null | sed 's/\.exe$$//' | sort | tr '\n' ' '); \
	 want=$$(ls tests/*_test.cpp | sed 's|^tests/||; s|\.cpp$$||' | grep -v '^linux_hid_test$$' | sort | tr '\n' ' '); \
	 if [ "$$built" != "$$want" ]; then \
	   echo "test: tests/ and this recipe disagree" >&2; \
	   echo "  ran:   $$built" >&2; \
	   echo "  files: $$want" >&2; \
	   echo "  add the missing test to the 'test' target (and to README's test count)" >&2; \
	   exit 1; \
	 fi; \
	 echo "test: $$(echo $$built | wc -w) tests passed"

.PHONY: clean test
