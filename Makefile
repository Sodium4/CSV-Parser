CC = gcc
CFLAGS = -Wall -Wextra -O2
BUILD_DIR = build
TARGET = $(BUILD_DIR)/csvparser
SRC = main.c

all: $(TARGET)

$(TARGET): $(SRC) | $(BUILD_DIR)
	$(CC) $(CFLAGS) -o $@ $^

$(BUILD_DIR):
	mkdir -p $@

clean:
	rm -f $(TARGET)
	rm -rf $(BUILD_DIR)

.PHONY: all clean
