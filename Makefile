# Makefile - railsys 构建、清理与 AddressSanitizer 构建

CXX := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -Werror -Iinclude

SRCS := $(shell find src -name '*.cpp')
OBJS := $(SRCS:.cpp=.o)
TARGET := railsys

.PHONY: all clean asan

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $(CXXFLAGS) $(OBJS) -o $(TARGET)

src/%.o: src/%.cpp include/railsys.hpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

asan:
	$(CXX) $(CXXFLAGS) -fsanitize=address -g $(SRCS) -o $(TARGET)