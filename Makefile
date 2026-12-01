CXX = g++
CXXFLAGS = -std=c++17 -Wall -Wextra -pthread -Iinclude -Isrc -I.

.PHONY: all clean

all: gateway

gateway: src/main.cpp src/gateway.cpp
	$(CXX) $(CXXFLAGS) $^ -o $@

clean:
	rm -f gateway