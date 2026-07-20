CXX = clang++
CXXFLAGS = -g -std=c++20 \
		   -I/opt/homebrew/include

SRC_DIR = src
BUILD_DIR = build
TARGET = $(BUILD_DIR)/nes

CXXFLAGS += $(addprefix -I, $(EXTERNAL_DIRS))


SRCS = $(shell find $(SRC_DIR) -name "*.cpp")

OBJS = $(patsubst %.cpp,$(BUILD_DIR)/%.o,$(filter %.cpp,$(SRCS))) \
       $(patsubst %.c,$(BUILD_DIR)/%.o,$(filter %.c,$(SRCS)))

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CXX) $^ -o $@ $(LIB)

$(BUILD_DIR)/%.o: %.cpp
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

$(BUILD_DIR)/%.o: %.c
	@mkdir -p $(dir $@)
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -rf $(BUILD_DIR)/$(SRC_DIR)

clean-all:
	rm -rf $(BUILD_DIR)

run: $(TARGET)
	./$(TARGET)

.PHONY: all clean run

