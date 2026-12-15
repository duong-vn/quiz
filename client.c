#define _POSIX_C_SOURCE 200809L

#include <arpa/inet.h>
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <termios.h>
#include <unistd.h>

struct connection {
    int socket;
    int wake;
};

static volatile sig_atomic_t signal_wake;

static void stop_on_signal(int signal_number)
{
    int saved = errno;
    (void)signal_number;
    (void)write((int)signal_wake, "x", 1);
    errno = saved;
}

/* The wake pipe stays readable once either the receiver or a signal stops input. */
static int wait_io(int fd, short events, int wake, int timeout)
{
    struct pollfd fds[] = {{wake, POLLIN, 0}, {fd, events, 0}};
    int n;
    do {
        n = poll(fds, 2, timeout);
    } while (n < 0 && errno == EINTR);
    return n <= 0 ? n : (fds[0].revents ? 0 : 1);
}

static long positive(const char *text, long max)
{
    if (!*text || text[strspn(text, "0123456789")])
        return 0;
    errno = 0;
    long n = strtol(text, NULL, 10);
    return !errno && n > 0 && n <= max ? n : 0;
}

static void *receive_lines(void *arg)
{
    const struct connection *conn = arg;
    char chunk[4096];
    /* shortcut: discard server lines over 64 KiB, upgrade if the protocol needs larger messages. */
    char line[65536 + 1];
    size_t used = 0;
    int too_long = 0;
    for (;;) {
        ssize_t n = recv(conn->socket, chunk, sizeof chunk, 0);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            if (n < 0)
                perror("Lỗi nhận dữ liệu");
            break;
        }
        for (ssize_t i = 0; i < n; ++i) {
            unsigned char c = (unsigned char)chunk[i];
            if (c == '\n') {
                line[used] = '\0';
                printf("\n%s\n", too_long ? "Bỏ qua dòng quá dài từ máy chủ." : line);
                fflush(stdout);
                used = 0;
                too_long = 0;
            } else if (used < sizeof line - 1) {
                line[used++] = (c < 32 && c != '\t') || c == 127 ? '?' : (char)c;
            } else {
                too_long = 1;
            }
        }
    }
    ssize_t notified;
    do {
        notified = write(conn->wake, "x", 1);
    } while (notified < 0 && errno == EINTR);
    puts("\nKết nối đã đóng.");
    fflush(stdout);
    return NULL;
}

static int send_line(int socket_fd, int wake, const char *line, size_t length)
{
    while (length) {
        int ready = wait_io(socket_fd, POLLOUT, wake, -1);
        if (ready <= 0)
            return ready;
        ssize_t n = send(socket_fd, line, length, MSG_NOSIGNAL | MSG_DONTWAIT);
        if (n < 0 && (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK))
            continue;
        if (n <= 0)
            return -1;
        line += n;
        length -= (size_t)n;
    }
    return 1;
}

enum line_status { LINE_OK, LINE_INVALID, LINE_EOF, LINE_STOP, LINE_ERROR };

static enum line_status read_line(int wake, char *line, size_t capacity)
{
    size_t used = 0;
    int invalid = 0;
    for (;;) {
        int ready = wait_io(STDIN_FILENO, POLLIN, wake, -1);
        if (ready <= 0)
            return ready == 0 ? LINE_STOP : LINE_ERROR;
        unsigned char c;
        ssize_t n = read(STDIN_FILENO, &c, 1);
        if (n < 0 && (errno == EINTR || errno == EAGAIN))
            continue;
        if (n < 0)
            return LINE_ERROR;
        if (n == 0 && used == 0 && !invalid)
            return LINE_EOF;
        if (n == 0 || c == '\n') {
            line[used] = '\0';
            return invalid ? LINE_INVALID : LINE_OK;
        }
        if (used == capacity - 1 || c == '\0')
            invalid = 1;
        else
            line[used++] = (char)c;
    }
}

static int tty_set(const struct termios *settings)
{
    int rc;
    do {
        rc = tcsetattr(STDIN_FILENO, TCSAFLUSH, settings);
    } while (rc < 0 && errno == EINTR);
    return rc;
}

static enum line_status read_password(int wake, char *password, size_t capacity)
{
    struct termios saved;
    if (tcgetattr(STDIN_FILENO, &saved) < 0) {
        fputs("Cần terminal để nhập mật khẩu an toàn.\n", stderr);
        return LINE_INVALID;
    }
    struct termios hidden = saved;
    hidden.c_lflag &= ~(ECHO | ECHONL);
    if (tty_set(&hidden) < 0) {
        perror("Không thể tắt hiển thị mật khẩu");
        return LINE_ERROR;
    }
    fputs("Mật khẩu: ", stdout);
    fflush(stdout);
    enum line_status status = read_line(wake, password, capacity);
    int saved_errno = errno;
    if (tty_set(&saved) < 0) {
        perror("Không thể khôi phục terminal");
        return LINE_ERROR;
    }
    errno = saved_errno;
    puts("");
    return status;
}

static int token_ok(const char *s)
{
    if (!*s)
        return 0;
    for (; *s; ++s) {
        unsigned char c = (unsigned char)*s;
        if (c <= 32 || c == 127)
            return 0;
    }
    return 1;
}

static void wipe(char *s, size_t length)
{
    volatile char *p = s;
    while (length--)
        *p++ = 0;
}

static int interact(int socket_fd, int wake)
{
    static const struct {
        const char *name;
        const char *args;
    } commands[] = {
        {"REGISTER", "U"}, {"LOGIN", "U"}, {"PRACTICE", "NN"},
        {"CREATE", "NN"}, {"LIST", ""}, {"JOIN", "T"}, {"START", ""},
        {"ANSWER", "NA"}, {"SUBMIT", ""}, {"RESULTS", "T"},
        {"LEAVE", ""}, {"QUIT", ""}
    };
    /* shortcut: limit command and password input to 1023 bytes, upgrade if server limits require more. */
    char input[1024];
    for (;;) {
        fputs("quiz> ", stdout);
        fflush(stdout);
        enum line_status status = read_line(wake, input, sizeof input);
        if (status == LINE_STOP || status == LINE_EOF)
            return status == LINE_EOF;
        if (status == LINE_ERROR) {
            perror("Lỗi đọc lệnh");
            return -1;
        }
        if (status == LINE_INVALID) {
            puts("Dòng lệnh quá dài hoặc không hợp lệ.");
            continue;
        }

        char *save;
        char *name = strtok_r(input, " \t\r", &save);
        if (!name)
            continue;
        size_t cmd = 0;
        while (cmd < sizeof commands / sizeof commands[0] &&
               strcmp(name, commands[cmd].name) != 0)
            ++cmd;
        if (cmd == sizeof commands / sizeof commands[0]) {
            puts("Lệnh không hợp lệ. Dùng cú pháp đã in khi khởi động.");
            continue;
        }

        const char *args = commands[cmd].args;
        char request[2 * sizeof input + 2];
        size_t length = strlen(name);
        memcpy(request, name, length);
        int valid = 1;
        for (const char *kind = args; *kind; ++kind) {
            const char *token = strtok_r(NULL, " \t\r", &save);
            if (!token || !token_ok(token) ||
                (*kind == 'N' && !positive(token, INT_MAX)) ||
                (*kind == 'A' && (token[1] || !strchr("ABCD", token[0])))) {
                valid = 0;
                break;
            }
            request[length++] = ' ';
            size_t count = strlen(token);
            memcpy(request + length, token, count);
            length += count;
        }
        if (!valid || strtok_r(NULL, " \t\r", &save)) {
            puts(*args == 'U' ? "Chỉ nhập tên người dùng sau lệnh; không gõ mật khẩu trên dòng lệnh."
                             : "Sai số lượng hoặc giá trị tham số.");
            wipe(input, sizeof input);
            continue;
        }

        if (*args == 'U') {
            request[length++] = ' ';
            status = read_password(wake, request + length, sizeof input);
            if (status != LINE_OK || !token_ok(request + length)) {
                wipe(request, sizeof request);
                if (status == LINE_STOP || status == LINE_EOF)
                    return status == LINE_EOF;
                if (status == LINE_ERROR)
                    return -1;
                puts("Mật khẩu phải là một chuỗi không rỗng, không chứa khoảng trắng hoặc ký tự điều khiển.");
                continue;
            }
            length += strlen(request + length);
        }
        request[length++] = '\n';
        int sent = send_line(socket_fd, wake, request, length);
        if (*args == 'U')
            wipe(request, sizeof request);
        if (sent < 0) {
            perror("Lỗi gửi lệnh");
            return -1;
        }
        if (!sent)
            return 0;
        if (strcmp(name, "QUIT") == 0)
            return 1;
    }
}

int main(int argc, char **argv)
{
    assert(positive("1", 65535) == 1 && positive("65536", 65535) == 0 &&
           positive("0", 65535) == 0 && positive("1x", 65535) == 0);
    struct sockaddr_in server = {.sin_family = AF_INET};
    long port = argc == 3 ? positive(argv[2], 65535) : 0;
    if (!port || inet_pton(AF_INET, argv[1], &server.sin_addr) != 1) {
        fprintf(stderr, "Cách dùng: %s <IPv4> <cổng 1-65535>\n", argv[0]);
        return EXIT_FAILURE;
    }
    server.sin_port = htons((unsigned short)port);
    int socket_fd = socket(AF_INET, SOCK_STREAM, 0);
    if (socket_fd < 0) {
        perror("Không thể tạo socket");
        return EXIT_FAILURE;
    }
    if (connect(socket_fd, (struct sockaddr *)&server, sizeof server) < 0) {
        perror("Không thể kết nối máy chủ");
        close(socket_fd);
        return EXIT_FAILURE;
    }
    int wake[2];
    if (pipe(wake) < 0) {
        perror("Không thể tạo kênh báo ngắt");
        close(socket_fd);
        return EXIT_FAILURE;
    }
    signal_wake = wake[1];
    struct sigaction stop = {.sa_handler = stop_on_signal};
    struct sigaction ignore = {.sa_handler = SIG_IGN};
    sigemptyset(&stop.sa_mask);
    sigemptyset(&ignore.sa_mask);
    int result = EXIT_FAILURE;
    /* Exit cleanly on Ctrl-Z rather than leaving a suspended terminal without echo. */
    if (fcntl(wake[1], F_SETFL, O_NONBLOCK) < 0 ||
        sigaction(SIGINT, &stop, NULL) < 0 || sigaction(SIGTERM, &stop, NULL) < 0 ||
        sigaction(SIGHUP, &stop, NULL) < 0 || sigaction(SIGQUIT, &stop, NULL) < 0 ||
        sigaction(SIGTSTP, &stop, NULL) < 0 || sigaction(SIGPIPE, &ignore, NULL) < 0) {
        perror("Không thể thiết lập báo ngắt");
        goto done;
    }

    puts("Lệnh (viết hoa, không gõ dấu < >):\n"
         "  REGISTER <tên> | LOGIN <tên>  (mật khẩu nhập riêng, không hiện)\n"
         "  PRACTICE <số_câu> <giây> | CREATE <số_câu> <giây>\n"
         "  LIST | JOIN <phòng> | START | LEAVE\n"
         "  ANSWER <số_thứ_tự_câu_từ_1> <A|B|C|D> | SUBMIT\n"
         "  RESULTS <phòng> | QUIT\n"
         "Chỉ dùng máy chủ và mạng tin cậy: TCP không mã hóa mật khẩu.");
    fflush(stdout);
    struct connection conn = {socket_fd, wake[1]};
    pthread_t receiver;
    int rc = pthread_create(&receiver, NULL, receive_lines, &conn);
    if (rc != 0) {
        fprintf(stderr, "Không thể tạo luồng nhận: %s\n", strerror(rc));
        goto done;
    }
    int status = interact(socket_fd, wake[0]);
    if (status > 0) {
        shutdown(socket_fd, SHUT_WR);
        /* shortcut: wait up to two seconds for the final reply, upgrade if a quit handshake is specified. */
        (void)wait_io(-1, 0, wake[0], 2000);
    }
    shutdown(socket_fd, SHUT_RDWR);
    pthread_join(receiver, NULL);
    result = status < 0 ? EXIT_FAILURE : EXIT_SUCCESS;

done:
    close(socket_fd);
    close(wake[1]);
    close(wake[0]);
    return result;
}
