CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -pedantic

TARGET = server
SRC = main.c

PKG_CONFIG ?= pkg-config
VALKEY_CFLAGS := $(shell $(PKG_CONFIG) --cflags valkey 2>/dev/null)
VALKEY_LIBS := $(shell $(PKG_CONFIG) --libs valkey 2>/dev/null)

ifeq ($(strip $(VALKEY_LIBS)),)
  VALKEY_LIBS = -lvalkey
endif

all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) $(VALKEY_CFLAGS) -o $@ $(SRC) -levent $(VALKEY_LIBS) -lmicrohttpd

clean:
	rm -f $(TARGET)


# gcc test.c -lmicrohttpd