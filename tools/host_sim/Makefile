CC ?= gcc
SDK ?= /home/dhiraj/vxp/MyApp/sdk
CFLAGS = -O0 -g -Wall -Wextra -Wno-unused-parameter -DHOST_SIM \
         -I. -I../../src -I"$(SDK)/include"
SRCS = host_stubs.c host_main.c \
       ../../src/main.c ../../src/api.c ../../src/audio.c \
       ../../src/config.c ../../src/demo.c ../../src/json.c \
       ../../src/demo_mp3.c ../../src/mp4aac.c \
       ../../src/inflate.c

all: host_sim

host_sim: $(SRCS)
	$(CC) $(CFLAGS) -o $@ $(SRCS) -lm

run: host_sim
	mkdir -p out/fs
	./host_sim
	./host_sim server
	python3 bmp2png.py out

clean:
	rm -f host_sim out/*.bmp out/*.png out/fs/*
