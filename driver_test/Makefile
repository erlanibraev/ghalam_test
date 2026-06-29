obj-m += stackdev.o

KDIR ?= /lib/modules/$(shell uname -r)/build
PWD  := $(shell pwd)

all:
	$(MAKE) -C $(KDIR) M=$(PWD) modules
	$(CC) -Wall -O2 -o stack_test stack_test.c

clean:
	$(MAKE) -C $(KDIR) M=$(PWD) clean
	rm -f stack_test
