# [new file] Builds the stub. Not for a Mac: powerpc-linux-gnu-gcc
# (Debian, Ubuntu), and qemu-ppc for host-test.
CC = powerpc-linux-gnu-gcc
CFLAGS = -mcpu=750 -mbig -m32 -Os -mmultiple -ffreestanding -fno-builtin -fno-pic -mno-sdata -msdata=none \
         -fno-stack-protector -fno-asynchronous-unwind-tables -fno-jump-tables -Wall -Wextra
SCRATCH = $(foreach r,14 15 16 17 18 19 20 21 22 23 24 25 26 27 28 29 30,-fcall-used-r$(r)) -ffixed-r31

stub.bin: stub.elf
	powerpc-linux-gnu-objcopy -O binary $< $@
	@echo "stub: $$(stat -c %s $@) bytes"
stub.elf: start.o stub.o link.ld
	$(CC) -nostdlib -static -Wl,-T,link.ld -Wl,--build-id=none -o $@ start.o stub.o
stub.o: stub.c ../wiira.h ../ipc.h
	$(CC) $(CFLAGS) -c $< -o $@
start.o: start.S
	$(CC) -mcpu=750 -c $< -o $@ -Wa,-mregnames -Wa,--noexecstack
# The agent's arrival, run under qemu-ppc: the loader's own copy, a
# spoilt one, another version, and none.
test/host: test/host.c stub.c ../wiira.h ../ipc.h ../agent/agent.bin
	$(CC) -mcpu=750 -mbig -m32 -O1 -static -fno-builtin -Wall -o $@ test/host.c
host-test: test/host
	qemu-ppc ./test/host ../agent/agent.bin
clean:
	rm -f *.o *.elf *.bin
