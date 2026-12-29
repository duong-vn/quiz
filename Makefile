CC = gcc
CFLAGS = -std=c11 -O2 -Wall -Wextra -Wpedantic
CPPFLAGS += -D_GNU_SOURCE

all: server client

server: server.c game.c auth.c store.c web.c quiz.h web.h
	$(CC) $(CPPFLAGS) $(CFLAGS) -o $@ server.c game.c auth.c store.c web.c -lsqlite3 -lcrypt

client: client.c
	$(CC) $(CPPFLAGS) $(CFLAGS) -pthread -o $@ client.c

test: all
	python3 test_quiz.py
	python3 test_web.py

.PHONY: all test
