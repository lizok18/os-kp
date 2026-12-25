#define _DEFAULT_SOURCE
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <time.h>
#include <unistd.h>
#include "common.h"

typedef struct {
    int  used, need, n, started;
    char name[LEN], word[LEN];
    int  pl[MAX_CL];               /* номера ячеек игроков */
} Game;

static Shared *sh;
static Game games[MAX_GAMES];
static int where[MAX_CL];          /* в какой игре клиент, -1 - ни в какой */
static volatile sig_atomic_t stop = 0;

static const char *words[] = {
    "game", "code", "word", "star", "moon", "house", "water", "light",
    "table", "chair", "river", "stone", "tiger", "horse", "garden",
    "planet", "window", "kernel", "memory", "process"
};
#define NWORDS (int)(sizeof words / sizeof words[0])

static void on_sig(int s) { (void)s; stop = 1; }

/* Положить сообщение в очередь клиента s */
static void event(int s, const char *fmt, ...)
{
    Slot *c = &sh->cl[s];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(c->ev[c->ev_w % EVN], MSG, fmt, ap);
    va_end(ap);
    c->ev_w++;
}

/* Сообщение всем игрокам игры g, кроме except */
static void to_game(int g, int except, const char *msg)
{
    for (int i = 0; i < games[g].n; i++)
        if (games[g].pl[i] != except)
            event(games[g].pl[i], "%s", msg);
}

static int find_game(const char *name)
{
    for (int g = 0; g < MAX_GAMES; g++)
        if (games[g].used && strcmp(games[g].name, name) == 0) return g;
    return -1;
}

static void start_game(int g)
{
    char m[MSG];
    games[g].started = 1;
    strcpy(games[g].word, words[rand() % NWORDS]);
    printf("Игра '%s' началась, слово: %s\n", games[g].name, games[g].word);
    snprintf(m, MSG, "Игра началась! Угадайте слово из %zu букв", strlen(games[g].word));
    to_game(g, -1, m);
}

/* Убрать игрока из игры; остальные продолжают играть */
static void leave_game(int s)
{
    int g = where[s];
    if (g < 0) return;
    Game *G = &games[g];
    char m[MSG];

    for (int i = 0; i < G->n; i++)
        if (G->pl[i] == s) { G->pl[i] = G->pl[--G->n]; break; }
    where[s] = -1;
    printf("%s вышел из игры '%s'\n", sh->cl[s].name, G->name);

    if (G->n == 0) { G->used = 0; return; }   /* игроков не осталось */
    snprintf(m, MSG, "Игрок %s вышел. Игра продолжается, игроков: %d",
             sh->cl[s].name, G->n);
    to_game(g, -1, m);
}

static void handle(int s)
{
    Slot *c = &sh->cl[s];
    int g = where[s];
    char m[MSG];

    c->ans[0] = '\0';
    switch (c->req) {
    case R_LIST:
        strcpy(c->ans, "Игры:");
        for (int i = 0; i < MAX_GAMES; i++) {
            if (!games[i].used) continue;
            snprintf(m, MSG, "\n  %s (%d/%d)%s", games[i].name, games[i].n,
                     games[i].need, games[i].started ? " - идёт" : "");
            strncat(c->ans, m, sizeof c->ans - strlen(c->ans) - 1);
        }
        break;

    case R_CREATE:
        if (g >= 0) { strcpy(c->ans, "Вы уже в игре"); break; }
        if (find_game(c->arg) >= 0) { strcpy(c->ans, "Такая игра уже есть"); break; }
        if (c->num < 1 || c->num > MAX_CL) { strcpy(c->ans, "Неверное число игроков"); break; }
        for (g = 0; g < MAX_GAMES && games[g].used; g++) ;
        if (g == MAX_GAMES) { strcpy(c->ans, "Нет свободных мест для игры"); break; }

        memset(&games[g], 0, sizeof games[g]);
        games[g].used = 1;
        games[g].need = c->num;
        strcpy(games[g].name, c->arg);
        games[g].pl[games[g].n++] = s;
        where[s] = g;
        snprintf(c->ans, sizeof c->ans, "Игра '%s' создана, игроков 1/%d", c->arg, c->num);
        if (games[g].need == 1) start_game(g);
        break;

    case R_JOIN:
        if (g >= 0) { strcpy(c->ans, "Вы уже в игре"); break; }
        g = find_game(c->arg);
        if (g < 0) { strcpy(c->ans, "Игра не найдена"); break; }
        if (games[g].started) { strcpy(c->ans, "Игра уже идёт"); break; }

        snprintf(m, MSG, "Игрок %s присоединился (%d/%d)",
                 c->name, games[g].n + 1, games[g].need);
        to_game(g, -1, m);
        games[g].pl[games[g].n++] = s;
        where[s] = g;
        snprintf(c->ans, sizeof c->ans, "Вы в игре '%s' (%d/%d)",
                 games[g].name, games[g].n, games[g].need);
        if (games[g].n == games[g].need) start_game(g);
        break;

    case R_GUESS: {
        if (g < 0 || !games[g].started) { strcpy(c->ans, "Игра ещё не началась"); break; }
        Game *G = &games[g];
        size_t len = strlen(G->word);
        int bulls = 0, cows = 0, a[26] = {0}, b[26] = {0}, bad = 0;

        if (strlen(c->arg) != len) {
            snprintf(c->ans, sizeof c->ans, "Нужно слово из %zu букв", len);
            break;
        }
        for (size_t i = 0; i < len; i++) {
            char ch = (char)tolower((unsigned char)c->arg[i]);
            c->arg[i] = ch;
            if (ch < 'a' || ch > 'z') { bad = 1; break; }
            if (ch == G->word[i]) bulls++;
            else { a[G->word[i] - 'a']++; b[ch - 'a']++; }
        }
        if (bad) { strcpy(c->ans, "Только латинские буквы"); break; }
        for (int k = 0; k < 26; k++) cows += a[k] < b[k] ? a[k] : b[k];

        if (bulls == (int)len) {
            snprintf(c->ans, sizeof c->ans, "ПОБЕДА! Слово: %s", G->word);
            snprintf(m, MSG, "Игрок %s угадал слово '%s'. Игра окончена", c->name, G->word);
            to_game(g, s, m);
            for (int i = 0; i < G->n; i++) where[G->pl[i]] = -1;
            G->used = 0;
        } else {
            snprintf(c->ans, sizeof c->ans, "%s: быков %d, коров %d", c->arg, bulls, cows);
            snprintf(m, MSG, "%s: %s -> быков %d, коров %d", c->name, c->arg, bulls, cows);
            to_game(g, s, m);
        }
        break;
    }

    case R_LEAVE:
        leave_game(s);
        strcpy(c->ans, "Вы вышли из игры");
        break;

    case R_QUIT:
        leave_game(s);
        printf("Клиент %s отключился\n", c->name);
        c->used = 0;
        break;
    }
    c->req = R_NONE;
    c->answered = 1;
}

int main(void)
{
    srand((unsigned)time(NULL));
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    /* создаём общую память и отображаем её через mmap */
    shm_unlink(SHM_NAME);
    int fd = shm_open(SHM_NAME, O_CREAT | O_RDWR, 0600);
    if (fd < 0 || ftruncate(fd, sizeof(Shared)) < 0) { perror("shm"); return 1; }
    sh = mmap(NULL, sizeof(Shared), PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    close(fd);
    if (sh == MAP_FAILED) { perror("mmap"); return 1; }
    memset(sh, 0, sizeof(Shared));

    /* мьютекс, общий для процессов */
    pthread_mutexattr_t at;
    pthread_mutexattr_init(&at);
    pthread_mutexattr_setpshared(&at, PTHREAD_PROCESS_SHARED);
    pthread_mutex_init(&sh->mtx, &at);

    for (int i = 0; i < MAX_CL; i++) where[i] = -1;
    sh->server_alive = 1;
    printf("Сервер запущен\n");

    while (!stop) {
        pthread_mutex_lock(&sh->mtx);
        for (int s = 0; s < MAX_CL; s++) {
            Slot *c = &sh->cl[s];
            if (!c->used) continue;
            if (kill(c->pid, 0) != 0 && errno == ESRCH) {   /* клиент упал */
                printf("Клиент %s пропал\n", c->name);
                leave_game(s);
                c->used = 0;
                continue;
            }
            if (c->req != R_NONE) handle(s);
        }
        pthread_mutex_unlock(&sh->mtx);
        fflush(stdout);
        usleep(10000);   /* 10 мс */
    }

    sh->server_alive = 0;
    munmap(sh, sizeof(Shared));
    shm_unlink(SHM_NAME);
    printf("\nСервер остановлен\n");
    return 0;
}