COMPILER ?= gcc
UNAME ?= $(shell uname)

SRCS = \
  ./main/dap.c \
  ./main/stlink.c \
  ./main/utils.c \
  ./main/xiprog.c \
  ./targets/target.c \
  ./targets/target_st_stm32g0.c \
  ./targets/target_st_stm32g4.c \
  ./targets/target_gd_gd32f4xx.c \
  ./targets/target_puya_py32system.c \
  ./targets/target_puya_py32f002a.c \
  ./targets/target_puya_py32f002b.c \
  ./targets/target_puya_py32f040.c \

HDRS = \
  ./main/dap.h \
  ./main/dbg.h \
  ./main/stlink.h \
  ./main/utils.h \
  ./main/xiprog.h \
  ./targets/target.h

ifeq ($(UNAME), Linux)
  INCLUDE_PATHS = -I./main -I./targets
  BIN = xiprog
  SRCS += ./main/dbg_lin.c
  LIBS += -ludev
else
  ifeq ($(UNAME), Darwin)
    BIN = xiprog
    SRCS += ./main/dbg_mac.c
    LIBS += -framework IOKit
    LIBS += -framework Foundation
    LIBS += -framework CoreFoundation
    LIBS += -framework Cocoa
  else
    INCLUDE_PATHS = -IC:/GCC/x86_64-w64-mingw32/include -I./main -I./targets
    LIB_PATHS = -LC:/GCC/x86_64-w64-mingw32/lib
    GCC_PATH = C:/GCC/bin/
    BIN = xiprog.exe
    SRCS += ./main/dbg_win.c
    LIBS += -lhid -lwinusb -lsetupapi
  endif
endif

CFLAGS += -W -Wall -Wextra -Oz -std=gnu11
#CFLAGS += -fno-diagnostics-show-caret

all: $(BIN)

$(BIN): $(SRCS) $(HDRS)
	$(GCC_PATH)$(COMPILER) $(CFLAGS) $(INCLUDE_PATHS) $(LIB_PATHS) $(SRCS) $(LIBS) -o $(BIN)

clean:
	rm -rvf $(BIN)

