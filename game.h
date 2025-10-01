#ifndef GAME_H
#define GAME_H

#include <stddef.h>

#define BOARD_SIZE 10
#define SHIP_LEN 5
#define MAX_NAME 20
#define MAX_LINE 256 /* longest line we ever accept from a client */

/* ---------- simple value types ---------- */
typedef struct
{
    int x, y;
} Cell;
typedef enum
{
    DIR_H = '-',
    DIR_V = '|'
} Direction;

/* ---------- player record kept by the server ---------- */
typedef struct Player
{
    int fd;                  /* socket descriptor                               */
    int registered;          /* 0 = still in REG phase; 1 = fully registered    */
    char name[MAX_NAME + 1]; /* NUL-terminated                                  */
    Cell ship[SHIP_LEN];     /* 5 cells occupied by the ship                    */
    int hit[SHIP_LEN];       /* parallel array - 1 means that cell is damaged   */
    /* --- input buffering --- */
    char inbuf[MAX_LINE];
    int in_len;
    /* --- linked-list --- */
    struct Player *next;
} Player;

/* Linked-list helpers */
void add_player(Player **head, Player *p);
void remove_player(Player **head, Player *p);
Player *find_by_fd(Player *head, int fd);
Player *find_by_name(Player *head, const char *name);

/* Registration helper – returns 0 on success
 *  -2  → syntax / bounds error        (“INVALID”)
 *  -3  → name already taken           (“TAKEN”)             */
int register_player(Player *p, const char *name,
                    int x, int y, Direction d,
                    Player *list_head);

/* Game mechanics */
int bomb_cell(Player *attacker, int x, int y,
              Player *roster, char *out, size_t out_sz);
/* out – filled with zero or more “HIT \n” or a single “MISS \n”
 * returns number of bytes written                                    */

int is_player_dead(Player *p);

#endif
