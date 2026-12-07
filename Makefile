# Plain Makefile alternative to CMake:  make && ./qo100-ft8-beacon
CXX      ?= g++
CXXFLAGS ?= -O2 -g0
CXXFLAGS += -std=c++17 -Wall -Wextra -Isrc
PKGS      = gtk+-3.0 libhackrf
GUI_CFLAGS := $(shell pkg-config --cflags $(PKGS))
GUI_LIBS   := $(shell pkg-config --libs $(PKGS)) -lpthread -ldl

CORE = src/Ft8Encoder.cpp src/Ft4Encoder.cpp src/CwEncoder.cpp src/RttyEncoder.cpp \
       src/JttyEncoder.cpp src/IqUsb.cpp src/ModeBurst.cpp src/Spectrogram.cpp src/TxWatchdog.cpp
APP  = $(CORE) src/Beacon.cpp src/HackRfTx.cpp src/PreviewWorker.cpp src/Spectrum3D.cpp src/main.cpp
TEST = $(CORE) tests/SelfTest.cpp

all: qo100-ft8-beacon qo100-ft8-selftest

qo100-ft8-beacon: $(APP:.cpp=.o)
	$(CXX) -o $@ $^ $(GUI_LIBS)

qo100-ft8-selftest: $(TEST:.cpp=.o)
	$(CXX) -o $@ $^ -lpthread

%.o: %.cpp $(wildcard src/*.h)
	$(CXX) $(CXXFLAGS) $(GUI_CFLAGS) -c $< -o $@

test: qo100-ft8-selftest
	./qo100-ft8-selftest

clean:
	rm -f src/*.o tests/*.o qo100-ft8-beacon qo100-ft8-selftest selftest_*.wav

.PHONY: all test clean
