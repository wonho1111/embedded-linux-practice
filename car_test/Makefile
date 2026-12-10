obj-m := pdev_drv.o hcsr04_drv.o buzzer_drv.o

KERNELDIR := /lib/modules/$(shell uname -r)/build
PWD := $(shell pwd)
CC := aarch64-linux-gnu-gcc

default:
	$(MAKE) -C $(KERNELDIR) M=$(PWD) modules
	$(CC) -Wall -o app_proj app_proj.c -lpthread
	$(CC) -Wall -o watchdog watchdog.c
	dtc -@ -I dts -O dtb -o my-pdev.dtbo my-pdev-overlay.dts
	dtc -@ -I dts -O dtb -o my-hcsr04.dtbo my-hcsr04-overlay.dts
	dtc -@ -I dts -O dtb -o my-buzzer.dtbo my-buzzer-overlay.dts

clean:
	rm -f *.o *.ko *.mod *.mod.c modules.order Module.symvers
	rm -f .*.*.cmd .*.*.*.cmd
	rm -rf .tmp_versions
	rm -f app_proj watchdog *.dtbo

nodes:
	sudo mknod /dev/mypdev0 c 120 0
	sudo mknod /dev/mypdev1 c 120 1
	sudo mknod /dev/myhcsr04 c 120 4
	sudo mknod /dev/mybuzzer c 120 8
	sudo chmod 666 /dev/mypdev0 /dev/mypdev1 /dev/myhcsr04 /dev/mybuzzer
