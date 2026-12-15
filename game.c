#include "quiz.h"
#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/random.h>
#include <time.h>

static struct { char text[QTEXT], key; } bank[BANK];
static Room rooms[ROOMS];
static int bank_size, sequence;

static long long now_ms(void)
{
    struct timespec ts;
    if (clock_gettime(CLOCK_MONOTONIC, &ts) < 0) abort();
    return (long long)ts.tv_sec*1000 + ts.tv_nsec/1000000;
}

int positive(const char *s, int max)
{
    if (!s || !*s || strspn(s,"0123456789") != strlen(s)) return 0;
    errno=0;
    long n=strtol(s,NULL,10);
    return !errno && n>0 && n<=max ? (int)n : 0;
}

int game_init(void)
{
    FILE *f=fopen("questions.tsv","r");
    if (!f) return -1;
    char line[1024];
    int valid=1;
    while (fgets(line,sizeof line,f)) {
        line[strcspn(line,"\r\n")]=0;
        char *p=line, *v[6];
        for (int i=0;i<6;i++) v[i]=strsep(&p,"\t");
        if (bank_size==BANK || p || !v[5] || strlen(v[5])!=1 || !strchr("ABCD",*v[5])) { valid=0; break; }
        for (int i=0;i<5;i++) if (!*v[i]) valid=0;
        if (!valid) break;
        int n=snprintf(bank[bank_size].text,QTEXT,"%s | A: %s | B: %s | C: %s | D: %s",v[0],v[1],v[2],v[3],v[4]);
        if (n<0 || n>=QTEXT) { valid=0; break; }
        bank[bank_size++].key=*v[5];
    }
    if (ferror(f)) valid=0;
    fclose(f);
    unsigned seed;
    if (getrandom(&seed,sizeof seed,0)!=sizeof seed) return -1;
    srand(seed); /* Sampling questions, not security material. */
    sequence=last_room();
    return valid && bank_size && sequence>=0 ? 0 : -1;
}

static Room *membership(const char *name, int *pos)
{
    for (int i=0;i<ROOMS;i++) for (int j=0;j<rooms[i].size;j++)
        if (!strcmp(name,rooms[i].members[j].name)) { *pos=j; return &rooms[i]; }
    return NULL;
}

static void paper(int c, Room *r)
{
    long long left=r->deadline-now_ms();
    reply(c,"EVENT BEGIN %d %lld",r->count,left>0 ? (left+999)/1000 : 0);
    for (int i=0;i<r->count;i++) reply(c,"QUESTION %d %s",i+1,bank[r->order[i]].text);
}

static void begin(Room *r)
{
    for (int i=0;i<bank_size;i++) r->order[i]=i;
    for (int i=0;i<r->count;i++) {
        int j=i+rand()%(bank_size-i), tmp=r->order[i];
        r->order[i]=r->order[j]; r->order[j]=tmp;
    }
    r->deadline=now_ms()+1000LL*r->seconds;
    for (int i=0;i<r->size;i++) paper(online(r->members[i].name),r);
}

static void finish(Room *r)
{
    int scores[MEMBERS]={0};
    for (int i=0;i<r->size;i++) for (int j=0;j<r->count;j++)
        scores[i]+=r->members[i].answers[j]==bank[r->order[j]].key;
    if (!r->practice && archive_room(r,scores)<0) {
        if (!r->retry) fputs("Không lưu được kết quả; giữ bài và thử lại.\n",stderr);
        r->retry=now_ms()+2000; return;
    }
    for (int i=0;i<r->size;i++) reply(online(r->members[i].name),"RESULT %d %d",scores[i],r->count);
    memset(r,0,sizeof *r);
}

/* Returns the next poll timeout. Expiration requires no client traffic. */
int game_tick(void)
{
    long long next=INT_MAX, now=now_ms();
    for (int i=0;i<ROOMS;i++) {
        Room *r=&rooms[i];
        if (!r->deadline) continue;
        long long due=r->retry ? r->retry : r->deadline;
        if (due<=now) { finish(r); if (!r->size) continue; due=r->retry; }
        if (due-now<next) next=due-now;
    }
    return next==INT_MAX ? -1 : (int)next;
}

void game_command(int c,const char *name,int n,char **a)
{
    int idx=0;
    Room *r=membership(name,&idx);
    const char *cmd=a[0];
    if (!strcmp(cmd,"@resume")) {
        if (r) {
            reply(c,"EVENT RESUME %d %s",r->id,r->members[idx].submitted?"SUBMITTED":r->deadline?"RUNNING":"WAITING");
            if (r->deadline>now_ms() && !r->members[idx].submitted) paper(c,r);
        }
        return;
    }
    if (!strcmp(cmd,"LIST") && n==1) {
        for (int i=0;i<ROOMS;i++) {
            Room *s=&rooms[i];
            if (s->size && !s->practice) reply(c,"ROOM %d %s %s %d %d %d",s->id,s->deadline?"RUNNING":"WAITING",s->members[0].name,s->count,s->seconds,s->size);
        }
        reply(c,list_archive(c)<0?"ERR STORAGE":"OK LIST"); return;
    }
    if (!strcmp(cmd,"RESULTS") && n==2) {
        int id=positive(a[1],INT_MAX);
        int found=id?show_scores(c,id):0;
        reply(c,found<0?"ERR STORAGE":found?"OK RESULTS":"ERR NO_FINISHED_ROOM"); return;
    }
    if ((!strcmp(cmd,"CREATE") || !strcmp(cmd,"PRACTICE")) && n==3) {
        int count=positive(a[1],bank_size<32?bank_size:32), seconds=positive(a[2],7200);
        if (r) { reply(c,"ERR ALREADY_IN_ROOM"); return; }
        if (!count || !seconds) { reply(c,"ERR LIMIT questions=1..%d seconds=1..7200",bank_size<32?bank_size:32); return; }
        for (int i=0;i<ROOMS;i++) if (!rooms[i].size) { r=&rooms[i]; break; }
        if (!r || sequence==INT_MAX) { reply(c,"ERR CAPACITY"); return; }
        r->practice=!strcmp(cmd,"PRACTICE"); r->id=r->practice?0:++sequence;
        r->count=count; r->seconds=seconds; r->size=1;
        strcpy(r->members[0].name,name);
        reply(c,"OK %s %d",cmd,r->id);
        if (r->practice) begin(r);
        return;
    }
    if (!strcmp(cmd,"JOIN") && n==2) {
        int id=positive(a[1],INT_MAX);
        if (id && !r) for (int i=0;i<ROOMS;i++) {
            Room *s=&rooms[i];
            if (s->id==id && s->size && !s->practice && !s->deadline && s->size<MEMBERS) {
                strcpy(s->members[s->size++].name,name); reply(c,"OK JOIN %d",id); return;
            }
        }
        reply(c,"ERR CANNOT_JOIN"); return;
    }
    if (!r) { reply(c,"ERR NOT_IN_ROOM_OR_BAD_COMMAND"); return; }
    if (!strcmp(cmd,"LEAVE") && n==1 && !r->deadline) {
        if (!idx) {
            for (int i=1;i<r->size;i++) reply(online(r->members[i].name),"EVENT CANCELLED %d",r->id);
            memset(r,0,sizeof *r);
        } else {
            memmove(&r->members[idx],&r->members[idx+1],(r->size-idx-1)*sizeof(Member));
            memset(&r->members[--r->size],0,sizeof(Member));
        }
        reply(c,"OK LEAVE"); return;
    }
    if (!strcmp(cmd,"START") && n==1 && !idx && !r->deadline) { reply(c,"OK START"); begin(r); return; }
    if (!r->deadline || now_ms()>=r->deadline || r->members[idx].submitted) { reply(c,"ERR NOT_EDITABLE"); return; }
    if (!strcmp(cmd,"ANSWER") && n==3) {
        int q=positive(a[1],r->count);
        if (q && strlen(a[2])==1 && strchr("ABCD",*a[2])) {
            r->members[idx].answers[q-1]=*a[2]; reply(c,"OK ANSWER %d",q); return;
        }
    }
    if (!strcmp(cmd,"SUBMIT") && n==1) {
        r->members[idx].submitted=1; reply(c,"OK SUBMIT");
        if (r->practice) finish(r);
        return;
    }
    reply(c,"ERR BAD_COMMAND");
}
