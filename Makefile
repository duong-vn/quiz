CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic
CPPFLAGS += -D_GNU_SOURCE

all: server client

server: server.c game.c auth.c store.c quiz.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ server.c game.c auth.c store.c -lsqlite3 -lcrypt

client: client.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o $@ client.c

test: all
	python3 test_quiz.py

.PHONY: all test
