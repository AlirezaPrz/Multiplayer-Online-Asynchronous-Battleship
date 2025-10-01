#include "game.h"
#include <string.h>
#include <stdio.h>

/* ------------ linked-list helpers ------------ */
void add_player(Player **head, Player *p)
{
    p->next = *head;
    *head = p;
}

void remove_player(Player **head, Player *p)
{
    for (Player **cur = head; *cur; cur = &(*cur)->next)
    {
        if (*cur == p)
        {
            *cur = p->next;
            return;
        }
    }
}

Player *find_by_fd(Player *h, int fd)
{
    while (h)
    {
        if (h->fd == fd)
            return h;
        h = h->next;
    }
    return NULL;
}

Player *find_by_name(Player *h, const char *n)
{
    while (h)
    {
        if (h->registered && strcmp(h->name, n) == 0)
            return h;
        h = h->next;
    }
    return NULL;
}

/* ------------ helpers for ship geometry ------------ */
static int make_ship(int cx, int cy, Direction d, Cell ship[SHIP_LEN])
{
    for (int i = 0; i < SHIP_LEN; i++)
    {
        int x, y;
        if (d == DIR_H)
        {
            x = cx - 2 + i;
            y = cy;
        }
        else
        {
            x = cx;
            y = cy - 2 + i;
        }
        /* out of bounds */
        if (x < 0 || x >= BOARD_SIZE || y < 0 || y >= BOARD_SIZE)
            return -1;
        ship[i].x = x;
        ship[i].y = y;
    }
    return 0;
}

/* ------------ registration check & commit ------------ */
int register_player(Player *p, const char *name,
                    int x, int y, Direction d,
                    Player *roster)
{
    /* syntax / charset check */
    size_t nlen = strlen(name);
    if (nlen == 0 || nlen > MAX_NAME)
        return -2;
    for (size_t i = 0; i < nlen; ++i)
    {
        char c = name[i];
        if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-'))
            return -2;
    }
    if (find_by_name(roster, name))
        return -3; /* TAKEN */

    Cell ship[SHIP_LEN];
    if (make_ship(x, y, d, ship) != 0)
        return -2; /* out of bounds */

    /* commit */
    strcpy(p->name, name);
    memcpy(p->ship, ship, sizeof(ship));
    memset(p->hit, 0, sizeof(p->hit));
    p->registered = 1;
    return 0;
}

/* ------------ bomb logic ------------ */
static int same(const Cell *c, int x, int y) { return c->x == x && c->y == y; }
static void mark(Player *p, int x, int y)
{
    for (int i = 0; i < SHIP_LEN; ++i)
        if (!p->hit[i] && p->ship[i].x == x && p->ship[i].y == y)
            p->hit[i] = 1;
}
int is_player_dead(Player *p)
{
    for (int i = 0; i < SHIP_LEN; ++i)
        if (!p->hit[i])
            return 0;
    return 1;
}

int bomb_cell(Player *atk, int x, int y,
              Player *roster, char *out, size_t cap)
{
    size_t pos = 0;
    int hit_flag = 0;
    char buf[128];

    for (Player *cur = roster; cur; cur = cur->next)
    {
        if (!cur->registered)
            continue;
        for (int i = 0; i < SHIP_LEN; ++i)
        {
            if (cur->hit[i])
                continue;
            if (cur->ship[i].x == x && cur->ship[i].y == y)
            {
                mark(cur, x, y);
                hit_flag = 1;
                int n = snprintf(buf, sizeof buf, "HIT %s %d %d %s\n",
                                 atk->name, x, y, cur->name);
                if (pos + n < cap)
                {
                    memcpy(out + pos, buf, n);
                    pos += n;
                }
                break; /* one HIT per victim is enough         */
            }
        }
    }
    if (!hit_flag)
    {
        pos += snprintf(out + pos, cap - pos, "MISS %s %d %d\n", atk->name, x, y);
    }
    return (int)pos;
}
