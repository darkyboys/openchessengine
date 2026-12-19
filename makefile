CXX      := g++
CXXFLAGS := -std=c++17 -O3 -Wall -Wextra -pthread

.PHONY: all clean run-cli run-gui

all: engine gui

engine: engine.cpp
	$(CXX) $(CXXFLAGS) engine.cpp -o engine

gui: gui.cpp engine.cpp httplib.h
	$(CXX) $(CXXFLAGS) -DENGINE_AS_LIB gui.cpp engine.cpp -o gui

run-gui: gui
	./gui

run-cli: engine
	./engine

clean:
	rm -f engine gui