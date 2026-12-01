TARGET = app
TARGET_NAME = mycalStatic2
OBJS = main.o
LIB_DIR = lib
LIB_TARGET = lib
LIB_TARGET_NAME = $(LIB_DIR)/libmycal.a
LIB_OBJS = $(LIB_DIR)/plus.o $(LIB_DIR)/minus.o
CC = aarch64-linux-gnu-gcc
AR = aarch64-linux-gnu-ar
CFLAGS = -c

all: $(TARGET)
	@echo "build finished!"

$(TARGET): $(OBJS) $(LIB_TARGET)
	$(CC) -o $(TARGET_NAME) $< $(LIB_TARGET_NAME)

$(LIB_TARGET): $(LIB_OBJS)
	$(AR) crv $(LIB_TARGET_NAME) $^

%.o: %.c
	$(CC) $(CFLAGS) -o $@ $< 

clean:
	@rm -f $(TARGET_NAME) $(OBJS) $(LIB_TARGET_NAME) $(LIB_OBJS)
	@echo "clean finished!"