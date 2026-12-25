#ifndef COMMON_H
#define COMMON_H

#include <pthread.h>
#include <sys/types.h>

#define SHM_NAME  "/bc_game"
#define MAX_CL    16      /* максимум клиентов */
#define MAX_GAMES 8       /* максимум игр */
#define LEN       64
#define MSG       256
#define EVN       16      /* размер очереди сообщений клиента */

enum { R_NONE, R_LIST, R_CREATE, R_JOIN, R_GUESS, R_LEAVE, R_QUIT };

/* Ячейка одного клиента в общей памяти */
typedef struct {
    int   used;
    pid_t pid;
    char  name[LEN];

    int   req;            /* запрос клиента (R_...) */
    char  arg[LEN];
    int   num;

    int   answered;       /* сервер ответил */
    char  ans[MSG * 4];

    int   ev_w, ev_r;     /* очередь сообщений от сервера */
    char  ev[EVN][MSG];
} Slot;

/* Вся общая память */
typedef struct {
    pthread_mutex_t mtx;
    int  server_alive;
    Slot cl[MAX_CL];
} Shared;

#endif