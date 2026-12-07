# PS5 Payload Hub - Native PS5 ELF Makefile

SDK      ?= /opt/ps5-payload-sdk
TARGET   := $(SDK)/target
CC       := $(SDK)/bin/prospero-clang
STRIP    := $(SDK)/bin/prospero-strip
HOST_CC  ?= cc
PYTHON   ?= python3

INCLUDES := -Iinclude -I$(TARGET)/include
LIBS     := $(TARGET)/lib/libcurl.a \
            $(TARGET)/lib/libmbedtls.a \
            $(TARGET)/lib/libmbedx509.a \
            $(TARGET)/lib/libmbedcrypto.a \
            -L$(TARGET)/lib \
            -lSceNetCtl -lSceNet -lpthread

SRCS := src/main.c \
        src/notify.c \
        src/json_util.c \
        src/config.c \
        src/state.c \
        src/launcher.c \
        src/updater.c \
        src/dns_fallback.c

OBJS := $(SRCS:.c=.o)
ELF  := ps5_hub.elf

CA_HEADER := include/assets_cacert_pem.h
CA_PEM    := build/cacert.pem

CFLAGS  := -Os -Wall -Wextra -ffunction-sections -fdata-sections $(INCLUDES)
LDFLAGS := -Wl,--gc-sections -Wl,--wrap=getaddrinfo

.PHONY: all clean test-host

all: $(ELF)

$(CA_HEADER):
	@mkdir -p build
	@if [ -f "$(TARGET)/etc/ca-bundle.crt" ]; then \
		cp "$(TARGET)/etc/ca-bundle.crt" "$(CA_PEM)"; \
	else \
		curl -fsSL -o "$(CA_PEM)" https://curl.se/ca/cacert.pem; \
	fi
	$(PYTHON) tools/gen_cacert.py "$(CA_PEM)" "$(CA_HEADER)"

src/updater.o: src/updater.c $(CA_HEADER)
	$(CC) $(CFLAGS) -c $< -o $@

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

$(ELF): $(CA_HEADER) $(OBJS)
	$(CC) $(CFLAGS) $(LDFLAGS) -o $@ $(OBJS) $(LIBS)
	$(STRIP) $@
	@ls -lh $@

test-host:
	@mkdir -p build
	$(HOST_CC) -O2 -Wall -Wextra -Werror -DHUB_HOST_TEST -Iinclude \
		tests/test_core.c \
		src/notify.c \
		src/json_util.c \
		src/config.c \
		src/state.c \
		src/updater.c \
		src/dns_fallback.c \
		-o build/test_core
	./build/test_core

clean:
	rm -rf build src/*.o $(CA_HEADER) $(ELF)
