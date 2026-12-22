# [new file] Builds the agent, its two test builds and the one for --wii-watch. Not for a Mac: powerpc-linux-gnu-gcc
# (Debian, Ubuntu), and qemu-ppc for host-test.
CC = powerpc-linux-gnu-gcc
CFLAGS = -mcpu=750 -mbig -m32 -Os -mmultiple -ffreestanding -fno-builtin -fno-pic -mno-sdata -msdata=none \
         -fno-stack-protector -fno-asynchronous-unwind-tables -fno-jump-tables -fno-shrink-wrap -Wall -Wextra
NAMES = agent agent-test1 agent-test2 agent-watch

all: $(NAMES:=.bin)

%.bin: %.elf
	powerpc-linux-gnu-objcopy -O binary -j .text $< $@
	@echo "$@: $$(stat -c %s $@) bytes"
%.elf: %.o link.ld
	$(CC) -nostdlib -static -Wl,-T,link.ld -Wl,--build-id=none -o $@ $< -lgcc
agent.o: agent.c ../wiira.h ../ipc.h
	$(CC) $(CFLAGS) -c $< -o $@
agent-test1.o: agent.c ../wiira.h ../ipc.h
	$(CC) $(CFLAGS) -DAGENT_TEST=1 -c $< -o $@
agent-test2.o: agent.c ../wiira.h ../ipc.h
	$(CC) $(CFLAGS) -DAGENT_TEST=2 -c $< -o $@
agent-watch.o: agent.c ../wiira.h ../ipc.h
	$(CC) $(CFLAGS) -DAGENT_TEST=3 -c $< -o $@
.SECONDARY:
clean:
	rm -f *.o *.elf *.bin

# The agent's list check and snapshot code, run under qemu-ppc on what
# wii/test/fake_wii.py dumped with DUMP=frame DUMPDIR=$(DIR).
DIR ?= /tmp
test/host: test/host.c agent.c ../wiira.h ../ipc.h
	$(CC) -mcpu=750 -mbig -m32 -O1 -static -fno-builtin -Wall -o $@ test/host.c
host-test: test/host
	qemu-ppc ./test/host $(DIR)
watch-test: test/watch.c agent.c ../wiira.h ../ipc.h
	$(CC) -mcpu=750 -mbig -m32 -O1 -static -fno-builtin -DAGENT_TEST=3 -Wall -o test/watch test/watch.c
	qemu-ppc ./test/watch
