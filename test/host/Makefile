CFLAGS = -std=c11 -Wall -Wextra -Werror -I../../main
SRCS = test_main.c ../../main/protocol.c ../../main/brew.c ../../main/rtc_regs.c ../../main/history.c ../../main/api_json.c ../../main/devices.c

build/test_host: $(SRCS) ../../main/*.h
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lm

.PHONY: test
test: build/test_host
	./build/test_host
