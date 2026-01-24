CC = gcc
SRC_DIR = src
INCLUDE_DIR = include
DEBUG_CFLAGS = -fsanitize=leak -Wall -Wextra
CFLAGS = -std=c99 -D_POSIX_C_SOURCE=200112L -I$(INCLUDE_DIR) $(DEBUG_CFLAGS) -O2
LIBS = -lasound -lsndfile -lmpg123 -lpthread -ltag_c -lm
TARGET = ngsmp
INSTALL_DIR = /usr/local/bin

SRCS = $(shell find $(SRC_DIR)/*.c)
OBJS = $(SRCS:.c=.o)

RED=\033[0;31m
GREEN=\033[0;32m
YELLOW=\033[0;33m
BLUE=\033[0;34m
CYAN=\033[0;36m
RESET=\033[0m

all: $(TARGET)

$(TARGET): $(OBJS)
	@printf "$(CYAN)[CCO] Compiling %+57s$(RESET)\n" "-> $@"
	@$(CC) $(OBJS) -o $(TARGET) $(LIBS)

%.o: %.c
	@printf "$(CYAN)[CC]  Compiling %-50s -> %s$(RESET)\n" "$<" "$@"
	@$(CC) $(CFLAGS) -c $< -o $@

clean:
	@rm -f $(OBJS)

remove:
	@rm -f $(TARGET) $(OBJS)
	@if [ -f "$(INSTALL_DIR)/$(TARGET)" ]; then \
		echo "Removing $(INSTALL_DIR)/$(TARGET)"; \
		sudo rm -f "$(INSTALL_DIR)/$(TARGET)"; \
	fi

install: $(TARGET)
	@sudo cp $(TARGET) $(INSTALL_DIR)/$(TARGET)
	@sudo chmod +x $(INSTALL_DIR)/$(TARGET)
	@echo "Installed to $(INSTALL_DIR)/$(TARGET)"

deps:
	@echo "Installing required dependencies..."
	@echo "Audio libraries:"
	@sudo apt-get update
	@sudo apt-get install -y libasound2-dev libsndfile1-dev libmpg123-dev libtagc0-dev
	@echo ""
	@echo "Embedded cover extraction tools (optional but recommended):"
	@echo "  Install one or more of:"
	@echo "    sudo apt-get install -y ffmpeg"
	@echo "    sudo apt-get install -y eyed3"
	@echo "    sudo apt-get install -y python3-mutagen"
	@echo "    sudo apt-get install -y mp3info"

.PHONY: all clean install deps
