#define _DEFAULT_SOURCE
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/select.h>
#include <unistd.h>
#include "common.h"

static Shared *sh;
static Slot *me;
static volatile sig_atomic_t stop = 0;

static void on_sig(int s) { (void)s; stop = 1; }

/* Отправить запрос и дождаться ответа */
static void request(int type, const char *arg, int num)
{
    pthread_mutex_lock(&sh->mtx);
    snprintf(me->arg, LEN, "%s", arg);
    me->num = num;
    me->answered = 0;
    me->req = type;
    pthread_mutex_unlock(&sh->mtx);

    for (;;) {
        usleep(5000);
        pthread_mutex_lock(&sh->mtx);
        int done = me->answered || !sh->server_alive;
        if (me->answered) printf("%s\n", me->ans);
        pthread_mutex_unlock(&sh->mtx);
        if (done) return;
    }
}

/* Показать новые сообщения от сервера; 0 - сервер остановлен */
static int show_events(void)
{
    pthread_mutex_lock(&sh->mtx);
    if (me->ev_w - me->ev_r > EVN) me->ev_r = me->ev_w - EVN;
    while (me->ev_r < me->ev_w) {
        printf("\r[*] %s\n> ", me->ev[me->ev_r % EVN]);
        me->ev_r++;
    }
    int alive = sh->server_alive;
    pthread_mutex_unlock(&sh->mtx);
    fflush(stdout);
    return alive;
}

int main(void)
{
    int fd = shm_open(SHM_NAME, O_RDWR, 0);
    if (fd < 0) { printf("Сервер не запущен\n"); return 1; }
    sh = mmap(NULL, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (sh == MAP_FAILED || !sh->server_alive) { printf("Сервер не запущен\n"); return 1; }

    char name[LEN] = "";
    printf("Ваше имя: ");
    if (!fgets(name, sizeof name, stdin)) return 0;
    name[strcspn(name, " \r\n")] = '\0';

    
    pthread_mutex_lock(&sh->mtx);
    for (int s = 0; s < MAX_CL; s++) {
        if (sh->cl[s].used) continue;
        me = &sh->cl[s];
        memset(me, 0, sizeof *me);
        me->used = 1;
        me->pid = getpid();
        strcpy(me->name, name[0] ? name : "player");
        break;
    }
    pthread_mutex_unlock(&sh->mtx);
    if (!me) { printf("Сервер заполнен\n"); return 1; }

    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_sig;           
    sigaction(SIGINT, &sa, NULL);

    printf("Команды:\n"
           "  /list                 - список игр\n"
           "  /create <имя> <N>     - создать игру на N игроков\n"
           "  /join <имя>           - войти в игру\n"
           "  /leave                - выйти из игры\n"
           "  /quit                 - выход\n"
           "  <слово>               - догадка\n> ");
    fflush(stdout);

    char line[128];
    while (!stop) {
        if (!show_events()) { printf("\nСервер остановлен\n"); break; }

        fd_set fs;
        FD_ZERO(&fs);
        FD_SET(0, &fs);
        struct timeval tv = { 0, 100000 };          
        if (select(1, &fs, NULL, NULL, &tv) <= 0) continue;
        if (!fgets(line, sizeof line, stdin)) break;

        char cmd[LEN] = "", arg[LEN] = "";
        int num = 0;
        sscanf(line, "%63s %63s %d", cmd, arg, &num);

        if (!cmd[0]) ;
        else if (!strcmp(cmd, "/quit")) break;
        else if (!strcmp(cmd, "/list")) request(R_LIST, "", 0);
        else if (!strcmp(cmd, "/create")) request(R_CREATE, arg, num);
        else if (!strcmp(cmd, "/join")) request(R_JOIN, arg, 0);
        else if (!strcmp(cmd, "/leave")) request(R_LEAVE, "", 0);
        else if (cmd[0] == '/') printf("Неизвестная команда\n");
        else request(R_GUESS, cmd, 0);

        printf("> ");
        fflush(stdout);
    }

    
    pthread_mutex_lock(&sh->mtx);
    me->req = R_QUIT;
    pthread_mutex_unlock(&sh->mtx);
    munmap(sh, sizeof(Shared));
    return 0;
}