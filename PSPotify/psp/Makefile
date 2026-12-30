TARGET = pspotify
OBJS = main.o render.o
CFLAGS = -O2 -G0 -Wall
BUILD_PRX = 1
PSP_FW_VERSION = 600
LIBS = -lpspnet_inet -lpspnet_apctl -lpspnet -lpsputility -lpspwlan -lpsppower
EXTRA_TARGETS = EBOOT.PBP
PSP_EBOOT_TITLE = PSPotify
PSPSDK = $(shell psp-config --pspsdk-path)
include $(PSPSDK)/lib/build.mak
