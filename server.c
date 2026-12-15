#include "quiz.h"
#include <arpa/inet.h>
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/uio.h>
#include <unistd.h>

enum { INPUT=2048, LINE=256, OUTPUT=65536, WORKERS=4 };
typedef struct {
    int fd, worker, registering, closing, failed, discard;
    size_t used, head, queued;
    char user[NAME], pending[NAME], input[INPUT], output[OUTPUT];
} Client;
static Client clients[CLIENTS];
static int workers;

int online(const char *name)
{
    for (int i=0;i<CLIENTS;i++) if (clients[i].fd>=0 && !clients[i].closing && !strcmp(clients[i].user,name)) return i;
    return -1;
}

void reply(int i,const char *format,...)
{
    if (i<0) return;
    Client *c=&clients[i];
    if (c->fd<0 || c->failed) return;
    char line[1024];
    va_list args;
    va_start(args,format); int n=vsnprintf(line,sizeof line,format,args); va_end(args);
    if (n<0 || (size_t)n>=sizeof line || (size_t)n+1>OUTPUT-c->queued) { c->failed=1; return; }
    line[n++]='\n';
    size_t tail=(c->head+c->queued)%OUTPUT, first=OUTPUT-tail;
    if (first>(size_t)n) first=(size_t)n;
    memcpy(c->output+tail,line,first); memcpy(c->output,line+first,(size_t)n-first); c->queued+=n;
}

static void flush(Client *c)
{
    size_t first=OUTPUT-c->head;
    if (first>c->queued) first=c->queued;
    struct iovec v[]={{c->output+c->head,first},{c->output,c->queued-first}};
    ssize_t n=writev(c->fd,v,c->queued>first?2:1);
    if (n>0) { c->head=(c->head+(size_t)n)%OUTPUT; c->queued-=(size_t)n; }
    else if (!n || (errno!=EINTR && errno!=EAGAIN && errno!=EWOULDBLOCK)) c->failed=1;
}

static void command(int i,char *line)
{
    Client *c=&clients[i];
    char *a[5], *save=NULL;
    int n=0;
    for (char *p=strtok_r(line," ",&save);p && n<5;p=strtok_r(NULL," ",&save)) a[n++]=p;
    if (n==0 || n==5 || a[0][0]<'A' || a[0][0]>'Z') { reply(i,"ERR BAD_COMMAND"); return; }
    if (!strcmp(a[0],"QUIT") && n==1) { reply(i,"OK QUIT"); c->closing=1; return; }
    int reg=!strcmp(a[0],"REGISTER");
    if (reg || !strcmp(a[0],"LOGIN")) {
        if (*c->user) { reply(i,"ERR ALREADY_LOGGED_IN"); return; }
        if (n!=3 || strlen(a[1])>=NAME || strspn(a[1],"abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789_")!=strlen(a[1]) || strlen(a[2])<8 || strlen(a[2])>72) { reply(i,"ERR FORMAT username=1..32 password=8..72"); return; }
        char hash[HASH]={0}; int found=lookup_hash(a[1],hash);
        if (found<0) { reply(i,"ERR STORAGE"); return; }
        if (reg && found) { reply(i,"ERR NAME_TAKEN"); return; }
        if (!reg && !found) { reply(i,"ERR LOGIN"); return; }
        if (workers>=WORKERS) { reply(i,"ERR AUTH_BUSY"); return; }
        c->worker=auth_worker(reg,a[2],hash);
        if (c->worker<0) { reply(i,"ERR AUTH_BUSY"); return; }
        workers++; strcpy(c->pending,a[1]); c->registering=reg; return;
    }
    if (!*c->user) { reply(i,"ERR LOGIN_REQUIRED"); return; }
    game_command(i,c->user,n,a);
}

static void drain(int i)
{
    Client *c=&clients[i];
    while (c->used && !c->failed && !c->closing && c->worker<0) {
        char *end=memchr(c->input,'\n',c->used);
        size_t len=end?(size_t)(end-c->input):c->used;
        if (!end && !c->discard && len<=LINE) return;
        if (!end) c->discard=1;
        else {
            int ok=!c->discard && len<=LINE;
            for (size_t j=0;ok && j<len;j++) ok=(unsigned char)c->input[j]>=32 && (unsigned char)c->input[j]<=126;
            if (!ok) reply(i,"ERR BAD_LINE");
            else { c->input[len]=0; command(i,c->input); }
            c->discard=0;
        }
        size_t consumed=len+(end!=NULL);
        c->used-=consumed; memmove(c->input,c->input+consumed,c->used);
        explicit_bzero(c->input+c->used,consumed);
    }
}

static void auth_done(int i)
{
    Client *c=&clients[i]; char result[HASH];
    ssize_t n=recv(c->worker,result,sizeof result,MSG_DONTWAIT);
    if (n<0 && (errno==EAGAIN || errno==EINTR)) return;
    close(c->worker); c->worker=-1; workers--;
    if (c->fd<0 || c->failed) return;
    if (n<=1 || result[n-1] || !strcmp(result,"!")) reply(i,"ERR AUTH_WORKER");
    else if (c->registering) {
        if (result[0]!='$' || save_user(c->pending,result)<0) reply(i,"ERR REGISTER");
        else reply(i,"OK REGISTER");
    } else if (strcmp(result,"1")) reply(i,"ERR LOGIN");
    else if (online(c->pending)>=0) reply(i,"ERR ALREADY_ONLINE");
    else {
        strcpy(c->user,c->pending); reply(i,"OK LOGIN");
        char *resume[]={"@resume"}; game_command(i,c->user,1,resume);
    }
    drain(i);
}

static void receive_input(int i)
{
    Client *c=&clients[i];
    ssize_t n=recv(c->fd,c->input+c->used,INPUT-c->used,0);
    if (n>0) { c->used+=(size_t)n; drain(i); }
    else if (!n) { if (c->used || c->discard) reply(i,"ERR INCOMPLETE"); c->closing=1; }
    else if (errno!=EAGAIN && errno!=EWOULDBLOCK && errno!=EINTR) c->failed=1;
}

static void accept_client(int listener)
{
    int fd=accept4(listener,NULL,NULL,SOCK_NONBLOCK|SOCK_CLOEXEC);
    if (fd<0) return;
    for (int i=0;i<CLIENTS;i++) if (clients[i].fd<0 && clients[i].worker<0) {
        clients[i]=(Client){.fd=fd,.worker=-1}; return;
    }
    close(fd);
}

int main(int argc,char **argv)
{
    int port=argc>=2?positive(argv[1],65535):0;
    struct sockaddr_in addr={.sin_family=AF_INET,.sin_port=htons((unsigned short)port)};
    if (!port || argc>3 || inet_pton(AF_INET,argc==3?argv[2]:"127.0.0.1",&addr.sin_addr)!=1) {
        fprintf(stderr,"Usage: %s PORT [BIND_IPv4]\n",argv[0]); return 2;
    }
    umask(0077);
    signal(SIGPIPE,SIG_IGN); signal(SIGCHLD,SIG_IGN);
    if (store_open()<0 || game_init()<0) { fputs("Không mở được quiz.db hoặc questions.tsv không hợp lệ.\n",stderr); return 1; }
    int fd=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0), yes=1;
    if (fd<0 || setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes)<0 || bind(fd,(struct sockaddr *)&addr,sizeof addr)<0 || listen(fd,64)<0) { perror("listen"); return 1; }
    for (int i=0;i<CLIENTS;i++) clients[i].fd=clients[i].worker=-1;
    printf("READY %d\n",port); fflush(stdout);
    for (;;) {
        int timeout=game_tick();
        struct pollfd p[1+2*CLIENTS]; p[0]=(struct pollfd){fd,POLLIN,0};
        for (int i=0;i<CLIENTS;i++) {
            Client *c=&clients[i];
            if (c->fd>=0 && (c->failed || (c->closing && !c->queued))) {
                close(c->fd); c->fd=-1; explicit_bzero(c->input,sizeof c->input);
            }
            short events=c->worker<0 && !c->closing ? POLLIN : 0;
            if (c->queued) events|=POLLOUT;
            p[1+i]=(struct pollfd){c->fd,events,0};
            p[1+CLIENTS+i]=(struct pollfd){c->worker,POLLIN,0};
        }
        int n=poll(p,1+2*CLIENTS,timeout);
        if (n<0) { if (errno==EINTR) continue; perror("poll"); return 1; }
        game_tick();
        for (int i=0;i<CLIENTS;i++) {
            Client *c=&clients[i]; short ev=p[1+i].revents;
            if (ev&(POLLERR|POLLNVAL)) c->failed=1;
            if (!c->failed && (ev&(POLLIN|POLLHUP)) && c->worker<0 && !c->closing) receive_input(i);
            if (!c->failed && (ev&POLLOUT) && c->queued) flush(c);
            if ((ev&POLLHUP) && !(ev&POLLIN)) c->failed=1;
            if (p[1+CLIENTS+i].revents) auth_done(i);
        }
        if (p[0].revents&POLLIN) accept_client(fd);
    }
}
