CC ?= gcc
ROOT := ../..
BUILD := build
CFLAGS := -std=gnu11 -Wall -Wextra -Werror -g -O1 -fsanitize=address,undefined \
          -D_DEFAULT_SOURCE -D_FILE_OFFSET_BITS=64 \
          -DVERSION_TAG=\"test\" -I$(ROOT)

SRCS := \
    $(ROOT)/cmd.c \
    $(ROOT)/cmd-linux.c \
    $(ROOT)/srv.c \
    $(ROOT)/notify.c \
    $(ROOT)/io.c \
    $(ROOT)/io-linux.c \
    $(ROOT)/self.c \
    $(ROOT)/self-linux.c \
    $(ROOT)/sha256.c \
    test_ftpsrv.c

.PHONY: test clean

test: $(BUILD)/test_ftpsrv
	./$(BUILD)/test_ftpsrv

$(BUILD)/test_ftpsrv: $(SRCS) | $(BUILD)
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lpthread

$(BUILD):
	mkdir -p $(BUILD)

clean:
	rm -rf $(BUILD)
