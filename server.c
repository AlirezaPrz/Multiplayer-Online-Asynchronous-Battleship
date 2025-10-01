#include "game.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <ctype.h>
#include <unistd.h>
#include <fcntl.h>
#include <signal.h>
#include <sys/types.h>
#include <sys/socket.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/epoll.h>

/* ---------- helpers ---------- */
static int set_nonblock(int fd)
{
    int fl = fcntl(fd, F_GETFL, 0);
    return (fl == -1) ? -1 : fcntl(fd, F_SETFL, fl | O_NONBLOCK);
}
static void fatal(const char *msg)
{
    perror(msg);
    exit(1);
}

/* ---------- I/O helpers (no partial sends in our tiny protocol) ---------- */
static void safe_send(Player **roster, Player *p, const char *msg, size_t n)
{
    ssize_t s = send(p->fd, msg, n, MSG_NOSIGNAL);
    if (s != (ssize_t)n)
    { /* drop bad / stuck peer */
        close(p->fd);
        remove_player(roster, p);
    }
}
static void bcast(Player **roster, const char *msg, size_t n)
{
    for (Player *c = *roster; c; c = c->next)
        if (c->registered)
            safe_send(roster, c, msg, n);
}

/* ---------- graceful disconnect ---------- */
static void kiss_goodbye(Player **roster, Player *p)
{
    if (p->registered)
    {
        char gg[64];
        int n = snprintf(gg, sizeof gg, "GG %s\n", p->name);
        bcast(roster, gg, n);
    }
    close(p->fd);
    remove_player(roster, p);
}

/* ---------- main ---------- */
int main(int argc, char *argv[])
{
    if (argc != 2)
    {
        fprintf(stderr, "usage: %s PORT\n", argv[0]);
        return 1;
    }
    int port = atoi(argv[1]);
    signal(SIGPIPE, SIG_IGN);

    /* ----- listening socket ----- */
    int sfd = socket(AF_INET, SOCK_STREAM, 0);
    if (sfd == -1)
        fatal("socket");
    int yes = 1;
    setsockopt(sfd, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof yes);
    struct sockaddr_in sa = {.sin_family = AF_INET, .sin_addr.s_addr = htonl(INADDR_ANY), .sin_port = htons(port)};
    if (bind(sfd, (struct sockaddr *)&sa, sizeof sa))
        fatal("bind");
    if (listen(sfd, 32))
        fatal("listen");
    if (set_nonblock(sfd))
        fatal("nonblock");

    /* ----- epoll setup ----- */
    int ep = epoll_create1(0);
    struct epoll_event ev = {.events = EPOLLIN, .data.fd = sfd};
    epoll_ctl(ep, EPOLL_CTL_ADD, sfd, &ev);

    Player *roster = NULL; /* linked list of all connections */
    struct epoll_event evs[64];

    for (;;)
    {
        int nready = epoll_wait(ep, evs, 64, -1);
        if (nready < 0 && errno == EINTR)
            continue;
        if (nready < 0)
            fatal("epoll_wait");

        for (int i = 0; i < nready; i++)
        {
            int fd = evs[i].data.fd;

            /* ========== new client? ========== */
            if (fd == sfd)
            {
                struct sockaddr_in ca;
                socklen_t sl = sizeof ca;
                int cfd = accept(sfd, (struct sockaddr *)&ca, &sl);
                if (cfd < 0)
                    continue; /* out of fds – ignore */
                set_nonblock(cfd);
                ev.events = EPOLLIN | EPOLLRDHUP;
                ev.data.fd = cfd;
                epoll_ctl(ep, EPOLL_CTL_ADD, cfd, &ev);

                Player *p = calloc(1, sizeof *p);
                p->fd = cfd;
                add_player(&roster, p);
                continue;
            }

            /* ========== existing client event ========== */
            Player *pl = find_by_fd(roster, fd);
            if (!pl)
            {
                close(fd);
                continue;
            } /* should not happen */

            if (evs[i].events & EPOLLRDHUP)
            { /* orderly shutdown */
                kiss_goodbye(&roster, pl);
                epoll_ctl(ep, EPOLL_CTL_DEL, fd, NULL);
                continue;
            }

            /* ---- read incoming bytes ---- */
            char tmp[128];
            ssize_t r = recv(fd, tmp, sizeof tmp, 0);
            if (r <= 0)
            { /* error or hung-up */
                kiss_goodbye(&roster, pl);
                epoll_ctl(ep, EPOLL_CTL_DEL, fd, NULL);
                continue;
            }
            if (pl->in_len + r >= MAX_LINE)
            { /* line too long */
                kiss_goodbye(&roster, pl);
                epoll_ctl(ep, EPOLL_CTL_DEL, fd, NULL);
                continue;
            }
            memcpy(pl->inbuf + pl->in_len, tmp, r);
            pl->in_len += (int)r;

            /* ---- process complete lines ---- */
            int start = 0;
            for (int k = 0; k < pl->in_len; k++)
                if (pl->inbuf[k] == '\n')
                {
                    pl->inbuf[k] = '\0';
                    char *line = pl->inbuf + start;

                    /* ---------- REG phase ---------- */
                    if (!pl->registered)
                    {
                        char nm[64];
                        int x, y;
                        char dch;
                        if (sscanf(line, "REG %20s %d %d %c", nm, &x, &y, &dch) == 4 && (dch == '-' || dch == '|'))
                        {
                            int rc = register_player(pl, nm, x, y, (dch == '-' ? DIR_H : DIR_V), roster);
                            const char *ans;
                            if (rc == 0)
                                ans = "WELCOME\n";
                            else if (rc == -3)
                                ans = "TAKEN\n";
                            else
                                ans = "INVALID\n";

                            safe_send(&roster, pl, ans, strlen(ans));
                            if (rc == 0)
                            {
                                char j[64];
                                int n = snprintf(j, sizeof j, "JOIN %s\n", pl->name);
                                bcast(&roster, j, n);
                            }
                        }
                        else
                            safe_send(&roster, pl, "INVALID\n", 8);

                        /* ---------- game phase ---------- */
                    }
                    else
                    {
                        int x, y;
                        if (sscanf(line, "BOMB %d %d", &x, &y) == 2)
                        {
                            char out[512];
                            int m = bomb_cell(pl, x, y, roster, out, sizeof out);
                            bcast(&roster, out, m);

                            /* kick out losers */
                            Player *cur = roster, *nx;
                            while (cur)
                            {
                                nx = cur->next;
                                if (cur->registered && is_player_dead(cur))
                                {
                                    kiss_goodbye(&roster, cur);
                                    epoll_ctl(ep, EPOLL_CTL_DEL, cur->fd, NULL);
                                }
                                cur = nx;
                            }
                        }
                        else
                            safe_send(&roster, pl, "INVALID\n", 8);
                    }

                    start = k + 1;
                } /* end for each '\n' */

            if (start)
            {
                memmove(pl->inbuf, pl->inbuf + start, pl->in_len - start);
                pl->in_len -= start;
            }
        }
    }
}
