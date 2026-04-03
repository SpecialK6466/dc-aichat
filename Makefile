#
# dc-aichat - AI Chatbot for Sega Dreamcast
# Requires: KallistiOS SDK, kos-ports (libcurl+mbedTLS, libconio, libcjson)
#
# Before building:
#   1. Place your API key in romdisk/apikey.txt
#   2. Download https://curl.se/ca/cacert.pem into romdisk/cacert.pem
#   3. source /opt/toolchains/dc/kos/environ.sh
#   4. make
#
# For Flycast / emulator testing (skips TLS peer verification):
#   make SKIP_SSL_VERIFY=1

TARGET = dc-aichat.elf
OBJS   = src/main.o src/ai_api.o src/entropy_dc.o romdisk.o

KOS_ROMDISK_DIR = romdisk
KOS_BUILD_SUBARCHS = pristine

# Pass SKIP_SSL_VERIFY=1 on the command line to disable TLS peer verification.
# Useful for Flycast where the cert bundle may cause issues.
# Never use on real hardware with a real API key.
ifdef SKIP_SSL_VERIFY
CFLAGS += -DSKIP_SSL_VERIFY=1
$(info *** SKIP_SSL_VERIFY=1: TLS peer verification disabled ***)
endif

all: check-romdisk rm-elf $(TARGET)

include $(KOS_BASE)/Makefile.rules

# Fail the build early with a clear message if either romdisk file is missing.
check-romdisk:
ifdef SKIP_SSL_VERIFY
	@test -f romdisk/apikey.txt || \
		(echo "ERROR: romdisk/apikey.txt is missing." && false)
else
	@test -f romdisk/apikey.txt || \
		(echo "ERROR: romdisk/apikey.txt is missing." && false)
	@test -f romdisk/cacert.pem || \
		(echo "ERROR: romdisk/cacert.pem is missing." && \
		 echo "       wget https://curl.se/ca/cacert.pem -O romdisk/cacert.pem" && false)
endif

clean: rm-elf
	-rm -f src/main.o src/ai_api.o src/entropy_dc.o romdisk.img

rm-elf:
	-rm -f $(TARGET)

$(TARGET): $(OBJS)
	kos-cc -o $(TARGET) $(OBJS) \
		-lcurl -lz -lmbedtls -lmbedx509 -lmbedcrypto \
		-lconio -lcjson

run: $(TARGET)
	$(KOS_LOADER) $(TARGET)

dist: $(TARGET)
	-rm -f src/main.o src/ai_api.o src/entropy_dc.o
	$(KOS_STRIP) $(TARGET)
