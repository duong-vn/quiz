#include "quiz.h"
#include <assert.h>
#include <limits.h>
#include <string.h>

sqlite3 *db;

static int prepare(sqlite3_stmt **stmt, const char *sql)
{
    return db && sqlite3_prepare_v2(db, sql, -1, stmt, NULL) == SQLITE_OK;
}

static int bind_text(sqlite3_stmt *stmt, int index, const char *text)
{
    return sqlite3_bind_text(stmt, index, text, -1, SQLITE_STATIC) == SQLITE_OK;
}

static int finish(sqlite3_stmt *stmt, int result)
{
    return sqlite3_finalize(stmt) == SQLITE_OK ? result : -1;
}

int store_open(void)
{
    static const char schema[] =
        "PRAGMA foreign_keys=ON;"
        "BEGIN;"
        "CREATE TABLE IF NOT EXISTS users(name TEXT NOT NULL PRIMARY KEY, hash TEXT NOT NULL);"
        "CREATE TABLE IF NOT EXISTS rooms("
        "id INTEGER PRIMARY KEY, owner TEXT NOT NULL, question_count INTEGER NOT NULL,"
        "seconds INTEGER NOT NULL, member_count INTEGER NOT NULL);"
        "CREATE TABLE IF NOT EXISTS scores("
        "room_id INTEGER NOT NULL REFERENCES rooms(id), position INTEGER NOT NULL,"
        "name TEXT NOT NULL, correct INTEGER NOT NULL, PRIMARY KEY(room_id, position));"
        "COMMIT;";

    if (db) return 0;
    if (sqlite3_open("quiz.db", &db) == SQLITE_OK &&
        sqlite3_exec(db, schema, NULL, NULL, NULL) == SQLITE_OK)
        return 0;
    sqlite3_close(db);
    db = NULL;
    return -1;
}

int lookup_hash(const char *name, char hash[HASH])
{
    sqlite3_stmt *stmt;
    if (!prepare(&stmt, "SELECT hash FROM users WHERE name=?")) return -1;
    if (!bind_text(stmt, 1, name)) return finish(stmt, -1);
    int rc = sqlite3_step(stmt);
    if (rc == SQLITE_DONE) return finish(stmt, 0);
    if (rc != SQLITE_ROW) return finish(stmt, -1);
    const unsigned char *text = sqlite3_column_text(stmt, 0);
    if (!text) return finish(stmt, -1);
    int len = sqlite3_column_bytes(stmt, 0);
    if (len >= HASH || memchr(text, '\0', len)) return finish(stmt, -1);
    memcpy(hash, text, len + 1);
    return finish(stmt, 1);
}

int save_user(const char *name, const char *hash)
{
    sqlite3_stmt *stmt;
    if (!prepare(&stmt, "INSERT INTO users(name, hash) VALUES(?, ?)")) return -1;
    int ok = bind_text(stmt, 1, name) && bind_text(stmt, 2, hash) &&
             sqlite3_step(stmt) == SQLITE_DONE;
    return finish(stmt, ok ? 0 : -1);
}

int last_room(void)
{
    sqlite3_stmt *stmt;
    if (!prepare(&stmt, "SELECT COALESCE(MAX(id), 0) FROM rooms")) return -1;
    if (sqlite3_step(stmt) != SQLITE_ROW) return finish(stmt, -1);
    sqlite3_int64 id = sqlite3_column_int64(stmt, 0);
    return finish(stmt, id >= 0 && id <= INT_MAX ? (int)id : -1);
}

int archive_room(const Room *room, const int scores[])
{
    sqlite3_stmt *stmt = NULL;
    if (!db || room->size < 0 || room->size > MEMBERS ||
        sqlite3_exec(db, "BEGIN", NULL, NULL, NULL) != SQLITE_OK)
        return -1;

    if (!prepare(&stmt, "INSERT INTO rooms(id, owner, question_count, seconds, member_count)"
                        " VALUES(?, ?, ?, ?, ?)")) goto rollback;
    int ok = sqlite3_bind_int(stmt, 1, room->id) == SQLITE_OK &&
             bind_text(stmt, 2, room->members[0].name) &&
             sqlite3_bind_int(stmt, 3, room->count) == SQLITE_OK &&
             sqlite3_bind_int(stmt, 4, room->seconds) == SQLITE_OK &&
             sqlite3_bind_int(stmt, 5, room->size) == SQLITE_OK &&
             sqlite3_step(stmt) == SQLITE_DONE;
    int rc = finish(stmt, ok ? 0 : -1);
    stmt = NULL;
    if (rc < 0 || !prepare(&stmt, "INSERT INTO scores(room_id, position, name, correct)"
                                  " VALUES(?, ?, ?, ?)")) goto rollback;
    if (sqlite3_bind_int(stmt, 1, room->id) != SQLITE_OK) goto rollback;
    for (int i = 0; i < room->size; i++) {
        if (sqlite3_bind_int(stmt, 2, i) != SQLITE_OK ||
            !bind_text(stmt, 3, room->members[i].name) ||
            sqlite3_bind_int(stmt, 4, scores[i]) != SQLITE_OK ||
            sqlite3_step(stmt) != SQLITE_DONE || sqlite3_reset(stmt) != SQLITE_OK)
            goto rollback;
    }
    rc = finish(stmt, 0);
    stmt = NULL;
    if (rc == 0 && sqlite3_exec(db, "COMMIT", NULL, NULL, NULL) == SQLITE_OK) {
        assert(sqlite3_get_autocommit(db));
        return 0;
    }

rollback:
    sqlite3_finalize(stmt);
    if (!sqlite3_get_autocommit(db)) sqlite3_exec(db, "ROLLBACK", NULL, NULL, NULL);
    return -1;
}

int list_archive(int client)
{
    sqlite3_stmt *stmt;
    if (!prepare(&stmt, "SELECT id, owner, question_count, seconds, member_count"
                        " FROM rooms ORDER BY id")) return -1;
    int rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        const char *owner = (const char *)sqlite3_column_text(stmt, 1);
        if (!owner) return finish(stmt, -1);
        reply(client, "ROOM %d FINISHED %s %d %d %d", sqlite3_column_int(stmt, 0), owner,
              sqlite3_column_int(stmt, 2), sqlite3_column_int(stmt, 3), sqlite3_column_int(stmt, 4));
    }
    return finish(stmt, rc == SQLITE_DONE ? 0 : -1);
}

int show_scores(int client, int id)
{
    sqlite3_stmt *stmt;
    if (!prepare(&stmt, "SELECT s.position, s.name, s.correct, r.question_count FROM rooms r"
                        " LEFT JOIN scores s ON s.room_id=r.id WHERE r.id=? ORDER BY s.position"))
        return -1;
    if (sqlite3_bind_int(stmt, 1, id) != SQLITE_OK) return finish(stmt, -1);
    int found = 0, rc;
    while ((rc = sqlite3_step(stmt)) == SQLITE_ROW) {
        found = 1;
        if (sqlite3_column_type(stmt, 0) == SQLITE_NULL) continue;
        const char *name = (const char *)sqlite3_column_text(stmt, 1);
        if (!name) return finish(stmt, -1);
        reply(client, "SCORE %s %d %d", name, sqlite3_column_int(stmt, 2), sqlite3_column_int(stmt, 3));
    }
    return finish(stmt, rc == SQLITE_DONE ? found : -1);
}
