#include "quiz.h"
#include <crypt.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

/* A bounded, short-lived process performs only the expensive hash. The
 * parent alone accesses SQLite and the TCP sockets. No threads before fork. */
int auth_worker(int registering, const char *password, const char *hash)
{
    int sv[2];
    if (socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, sv) < 0) return -1;
    pid_t pid = fork();
    if (pid < 0) { close(sv[0]); close(sv[1]); return -1; }
    if (pid == 0) {
        close(sv[0]);
        /* Drop inherited listener, client sockets, pipes and DB descriptors. */
        if (dup2(sv[1], 3) < 0) _exit(1);
        closefrom(4);
        char salt[CRYPT_GENSALT_OUTPUT_SIZE];
        const char *setting = registering ? crypt_gensalt_rn("$y$", 0, NULL, 0, salt, sizeof salt) : hash;
        const char *value = setting ? crypt(password, setting) : NULL;
        const char *result = "!";
        if (value && *value != '*' && strlen(value) < HASH)
            result = registering ? value : (strcmp(value, hash) == 0 ? "1" : "0");
        ssize_t n;
        do { n = send(3, result, strlen(result)+1, MSG_NOSIGNAL); } while (n < 0 && errno == EINTR);
        _exit(n < 0);
    }
    close(sv[1]);
    return sv[0];
}
