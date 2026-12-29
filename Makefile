# Makefile - railsys 核心库、CLI/TUI、测试与 AddressSanitizer 构建

CXX := g++
CXXFLAGS := -std=c++17 -Wall -Wextra -Werror -Iinclude

CORE_SRCS := src/loader.cpp src/seqlist.cpp src/slist.cpp \
             src/static_list.cpp src/date.cpp src/state.cpp src/route.cpp src/services.cpp \
             src/kmp.cpp src/bst.cpp src/hash.cpp src/btree.cpp src/index.cpp
APP_SRCS := src/main.cpp src/cmds.cpp src/tui.cpp

CORE_OBJS := $(CORE_SRCS:.cpp=.o)
APP_OBJS := $(APP_SRCS:.cpp=.o)
CORE_LIB := librailsys_core.a
TARGET := railsys

TEST_BIN := tests/test_core

.PHONY: all qt run-qt clean clean-qt asan test

all: $(TARGET)

$(CORE_LIB): $(CORE_OBJS)
	ar rcs $@ $(CORE_OBJS)

$(TARGET): $(APP_OBJS) $(CORE_LIB)
	$(CXX) $(CXXFLAGS) $(APP_OBJS) $(CORE_LIB) -o $(TARGET)

src/%.o: src/%.cpp include/railsys.hpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(TEST_BIN): tests/test_core.cpp $(CORE_LIB)
	$(CXX) $(CXXFLAGS) $< $(CORE_LIB) -o $@

test: $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -f $(CORE_OBJS) $(APP_OBJS) $(CORE_LIB) $(TEST_BIN) \
		$(TARGET) railsys_asan

asan:
	$(CXX) $(CXXFLAGS) -fsanitize=address -g \
		$(CORE_SRCS) $(APP_SRCS) -o railsys_asan
# Qt 图形界面（需要 qtbase5-dev 与 cmake）
qt: librailsys_core.a
	cmake -S qt -B build-qt -DCMAKE_BUILD_TYPE=Release
	cmake --build build-qt -j

run-qt: qt
	./scripts/run_qt.sh

clean-qt:
	rm -rf build-qt qt/railsys-qt
