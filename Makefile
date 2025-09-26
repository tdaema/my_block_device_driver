# https://qiita.com/ikwzm/items/0a1141eb597cd59549a9
#
# For in kernel tree variables
# 
obj-m := mybdd.o

#
# For out of kernel tree variables
#
KERNEL_SRC ?= /lib/modules/$(shell uname -r)/build

#
# For out of kernel tree rules
#
all:
	$(MAKE) -C $(KERNEL_SRC) M=$(PWD)

clean:
	$(MAKE) -C $(KERNEL_SRC) M=$(PWD) clean

