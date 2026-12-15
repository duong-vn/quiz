#ifndef QUIZ_H
#define QUIZ_H
#include <stddef.h>
#include <sqlite3.h>

enum { CLIENTS=64, ROOMS=64, MEMBERS=32, BANK=128, QTEXT=512, NAME=33, HASH=384 };
typedef struct { char name[NAME], answers[BANK]; int submitted; } Member;
typedef struct {
    int id, practice, count, seconds, size, order[BANK];
    long long deadline, retry;
    Member members[MEMBERS]; /* Owner stays first for the lifetime of the room. */
} Room;
extern sqlite3 *db;
void reply(int client, const char *format, ...) __attribute__((format(printf,2,3)));
int online(const char *name);
int store_open(void);
int lookup_hash(const char *name, char hash[HASH]);
int save_user(const char *name, const char *hash);
int last_room(void);
int archive_room(const Room *room, const int scores[]);
int list_archive(int client);
int show_scores(int client, int id);
int auth_worker(int registering, const char *password, const char *hash);
int game_init(void);
void game_command(int client, const char *name, int argc, char **argv);
int game_tick(void);
int positive(const char *text, int max);
#endif
