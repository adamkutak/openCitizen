# Standalone build of the engine-independent planet core, its tests and the preview tool.
# This does not need Unreal. The same sources under Source/PlanetCore are compiled by
# Unreal's own build system once the project exists.
#
#   make test      build and run the core tests
#   make map       build the planet_map preview tool (Intermediate/Standalone/planet_map)
#   make clean

ifeq ($(origin CXX), default)
CXX := $(shell command -v clang++ >/dev/null 2>&1 && echo clang++ || echo c++)
endif
OUT := Intermediate/Standalone

SHORTEN_FLAG := $(shell $(CXX) --version 2>/dev/null | grep -qi clang && echo -Wshorten-64-to-32)

# Mirrors the constraints Unreal compiles gameplay modules with: no exceptions, no RTTI,
# shadowing and narrowing conversions treated as errors.
CXXFLAGS := -std=c++20 -O2 -Wall -Wextra -Wshadow -Wfloat-conversion $(SHORTEN_FLAG) -Werror \
            -fno-exceptions -fno-rtti -ISource/PlanetCore/Public

CORE_SRC := $(wildcard Source/PlanetCore/Private/Core/*.cpp)
CORE_HDR := $(wildcard Source/PlanetCore/Public/*.h Source/PlanetCore/Private/Core/*.inl)
TEST_SRC := $(wildcard Tests/PlanetCore/*.cpp)
TEST_HDR := $(wildcard Tests/PlanetCore/*.h)
TEST_HDR += Source/SpaceGame/Private/PlanetFieldCardVisibility.h $(wildcard Tools/qa/ground_reference/Ground*.h)
MAP_SRC := $(wildcard Tools/planet_map/*.cpp)

.PHONY: test test-all test-biomes test-orbit map clean

test: $(OUT)/core_tests
	@python3 Tools/qa/run_core_tests.py $(OUT)/core_tests
	@bash Tools/planet_lab/check_jagged.sh
	@python3 Tools/qa/check_thread_tables.py

# Every Python test file as well, a few minutes: before a move, a release or a hand-over.
test-all: test
	@python3 Tools/qa/run_all_tests.py

# The biome part alone, for its own Python test: all of the core tests take minutes.
test-biomes: $(OUT)/biome_tests
	$(OUT)/biome_tests

BIOME_SRC := Tests/PlanetCore/TestMain.cpp Tests/PlanetCore/BiomeRegistryTests.cpp
$(OUT)/biome_tests: $(CORE_SRC) $(CORE_HDR) $(BIOME_SRC) $(TEST_HDR)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ITests/PlanetCore $(CORE_SRC) $(BIOME_SRC) -o $@

test-orbit: $(OUT)/orbital_approach $(OUT)/flight_handling
	$(OUT)/orbital_approach
	$(OUT)/flight_handling

FLIGHT_SRC := Source/SpaceGame/Private
$(OUT)/orbital_approach: $(CORE_SRC) $(CORE_HDR) Tests/Flight/OrbitalApproach.cpp \
        $(FLIGHT_SRC)/SpaceFlightModel.cpp $(FLIGHT_SRC)/SpaceOrbitalApproach.h $(FLIGHT_SRC)/SpaceMeadowApproach.h \
        Source/SpaceGame/Public/SpaceFlightModel.h
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffp-contract=off -I$(FLIGHT_SRC) -ISource/SpaceGame/Public \
	    Tests/Flight/OrbitalApproach.cpp $(FLIGHT_SRC)/SpaceFlightModel.cpp $(CORE_SRC) -o $@

FLIGHT_HDR := $(wildcard Source/SpaceGame/Public/Space*.h Source/SpaceGame/Private/Space*.h)
$(OUT)/flight_handling: Tests/Flight/FlightHandling.cpp $(FLIGHT_SRC)/SpaceFlightModel.cpp $(FLIGHT_HDR) Makefile
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ffp-contract=off -I$(FLIGHT_SRC) -ISource/SpaceGame/Public \
	    Tests/Flight/FlightHandling.cpp $(FLIGHT_SRC)/SpaceFlightModel.cpp -o $@

map: $(OUT)/planet_map

$(OUT)/core_tests: $(CORE_SRC) $(CORE_HDR) $(TEST_SRC) $(TEST_HDR)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) -ITests/PlanetCore $(CORE_SRC) $(TEST_SRC) -o $@

$(OUT)/planet_map: $(CORE_SRC) $(CORE_HDR) $(MAP_SRC)
	@mkdir -p $(OUT)
	$(CXX) $(CXXFLAGS) $(CORE_SRC) $(MAP_SRC) -o $@

clean:
	rm -rf $(OUT)
