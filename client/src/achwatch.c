/*
  [WII] New in this fork, for any console. --watch-ach ID: prints an achievement's logic once its set is loaded,
  then every frame its state, hit counts or a reset changes, with the
  values its conditions read. For finding out why an achievement did or
  did not unlock on a console.
*/

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "achwatch.h"
#include "log.h"
#include "rc_client_internal.h"
#include "rc_internal.h"

static unsigned g_id;
static char g_title[128];  /* or a title to look for */
static rc_client_achievement_info_t *g_ach;
static const void *g_game;
static char g_last[4096];

void achwatch_set(const char *id_or_title)
{
    char *end;
    unsigned long n = strtoul(id_or_title, &end, 10);

    if (*end == '\0' && n != 0) {
        g_id = (unsigned)n;
    } else {
        g_id = 0xFFFFFFFFu;
        snprintf(g_title, sizeof(g_title), "%s", id_or_title);
    }
}

static int title_is(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 32) != (*b | 32))
            return 0;
    return *a == *b;
}

static const char *size_name(uint8_t s)
{
    static const char *const n[] = {
        "8bit", "16bit", "24bit", "32bit", "lower4", "upper4", "bit0", "bit1", "bit2", "bit3", "bit4",
        "bit5", "bit6", "bit7", "bitcount", "16bitBE", "24bitBE", "32bitBE", "float", "mbf32", "mbf32LE",
        "floatBE", "double32", "double32BE", "var",
    };
    return s < sizeof(n) / sizeof(n[0]) ? n[s] : "?";
}

static const char *oper_name(uint8_t o)
{
    static const char *const n[] = {
        "=", "<", "<=", ">", ">=", "!=", "", "*", "/", "&", "^", "%", "+", "-", "-p", "+acc", "-acc", "->",
    };
    return o < sizeof(n) / sizeof(n[0]) ? n[o] : "?";
}

static const char *type_name(uint8_t t)
{
    static const char *const n[] = {
        "", "PauseIf ", "ResetIf ", "MeasuredIf ", "Trigger ", "Measured ", "AddSource ", "SubSource ",
        "AddAddress ", "Remember ", "AddHits ", "SubHits ", "ResetNextIf ", "AndNext ", "OrNext ",
    };
    return t < sizeof(n) / sizeof(n[0]) ? n[t] : "? ";
}

static void describe_memref(const rc_memref_t *m, char *out, size_t n, int depth);

void achwatch_describe(const void *memref, char *out, size_t n);

static void describe_operand(const rc_operand_t *op, char *out, size_t n, int depth)
{
    char inner[512];
    const char *pre = "";

    switch (op->type) {
        case RC_OPERAND_CONST:
            snprintf(out, n, "%u", op->value.num);
            return;
        case RC_OPERAND_FP:
            snprintf(out, n, "%g", op->value.dbl);
            return;
        case RC_OPERAND_RECALL:
            snprintf(out, n, "{recall}");
            return;
        case RC_OPERAND_DELTA:
            pre = "d";
            break;
        case RC_OPERAND_PRIOR:
            pre = "p";
            break;
        case RC_OPERAND_BCD:
            pre = "b";
            break;
        case RC_OPERAND_INVERTED:
            pre = "~";
            break;
        default:
            break;
    }
    describe_memref(op->value.memref, inner, sizeof(inner), depth);
    snprintf(out, n, "%s%s %s", pre, size_name(op->size), inner);
}

static void describe_memref(const rc_memref_t *m, char *out, size_t n, int depth)
{
    const rc_modified_memref_t *mm;
    char a[200], b[200];

    if (m == NULL) {
        snprintf(out, n, "?");
        return;
    }
    if (m->value.memref_type != RC_MEMREF_TYPE_MODIFIED_MEMREF) {
        snprintf(out, n, "0x%x", m->address);
        return;
    }
    if (depth > 6) {
        snprintf(out, n, "...");
        return;
    }
    mm = (const rc_modified_memref_t *)m;
    describe_operand(&mm->parent, a, sizeof(a), depth + 1);
    describe_operand(&mm->modifier, b, sizeof(b), depth + 1);
    if (mm->modifier_type == RC_OPERATOR_INDIRECT_READ)
        snprintf(out, n, "[%s]+%s", a, b);
    else
        snprintf(out, n, "(%s %s %s)", a, oper_name(mm->modifier_type), b);
}

/* The value a condition's operand has this frame, as rcheevos sees it. */
static unsigned operand_value(const rc_operand_t *op)
{
    if (op->type == RC_OPERAND_CONST)
        return op->value.num;
    if (!rc_operand_is_memref(op) || op->value.memref == NULL)
        return 0;
    if (op->type == RC_OPERAND_PRIOR)
        return op->value.memref->value.prior;
    return op->value.memref->value.value;
}

/* a word or phrase anywhere in s, case ignored */
static int has_word(const char *s, const char *w)
{
    size_t n = strlen(w);

    if (s == NULL || n == 0)
        return 0;
    for (; *s; s++) {
        size_t k = 0;
        while (k < n && s[k] && (s[k] | 32) == (w[k] | 32))
            k++;
        if (k == n)
            return 1;
    }
    return 0;
}

static rc_client_achievement_info_t *find(rc_client_t *client)
{
    rc_client_subset_info_t *s;
    rc_client_achievement_info_t *hit = NULL;
    unsigned i;
    int pass, n = 0;

    if (client == NULL || client->game == NULL)
        return NULL;
    for (s = client->game->subsets; s != NULL; s = s->next)
        for (i = 0; i < s->public_.num_achievements; i++)
            if (s->achievements[i].public_.id == g_id ||
                (g_title[0] && title_is(s->achievements[i].public_.title, g_title))) {
                g_id = s->achievements[i].public_.id;
                return &s->achievements[i];
            }
    if (!g_title[0])
        return NULL;
    /* no title is exactly that: a word of the title, then of the description */
    for (pass = 0; pass < 2 && n == 0; pass++)
        for (s = client->game->subsets; s != NULL; s = s->next)
            for (i = 0; i < s->public_.num_achievements; i++) {
                rc_client_achievement_info_t *a = &s->achievements[i];
                if (has_word(pass == 0 ? a->public_.title : a->public_.description, g_title)) {
                    if (n++ == 0)
                        hit = a;
                    log_info("watch: \"%s\" matches %u \"%s\": %s", g_title, a->public_.id,
                             a->public_.title, a->public_.description);
                }
            }
    if (n > 1)
        log_info("watch: watching the first; give its number to watch another");
    if (hit)
        g_id = hit->public_.id;
    else
        log_info("watch: no achievement's title or description has \"%s\"", g_title);
    return hit;
}

static void print_logic(void)
{
    const rc_condset_t *cs;
    int set = 0;

    log_info("watch %u \"%s\": %s", g_id, g_ach->public_.title, g_ach->public_.description);
    for (cs = g_ach->trigger->requirement; cs != NULL; cs = (set == 0 ? g_ach->trigger->alternative : cs->next), set++) {
        const rc_condition_t *c;
        int k = 1;

        log_info("  %s", set == 0 ? "core" : "alt");
        for (c = cs->conditions; c != NULL; c = c->next, k++) {
            char l[600], r[600];

            describe_operand(&c->operand1, l, sizeof(l), 0);
            describe_operand(&c->operand2, r, sizeof(r), 0);
            if (c->oper == RC_OPERATOR_NONE)
                log_info("    %d. %s%s", k, type_name(c->type), l);
            else if (c->required_hits)
                log_info("    %d. %s%s %s %s (%u hits)", k, type_name(c->type), l, oper_name(c->oper), r,
                         c->required_hits);
            else
                log_info("    %d. %s%s %s %s", k, type_name(c->type), l, oper_name(c->oper), r);
        }
        if (set > 0 && cs->next == NULL)
            break;
    }
}

void achwatch_frame(rc_client_t *client)
{
    static const char *const state[] = {"inactive", "waiting", "active", "paused", "reset", "triggered", "primed", "disabled"};
    const rc_condset_t *cs;
    char now[4096], vals[4096];
    size_t at = 0, va = 0;
    int set = 0;

    if (g_id == 0)
        return;
    if (client == NULL || client->game == NULL || (const void *)client->game != g_game) {
        g_game = client != NULL ? (const void *)client->game : NULL;
        g_ach = find(client);
        g_last[0] = '\0';
        if (g_ach != NULL && g_ach->trigger != NULL)
            print_logic();
        else if (client != NULL && client->game != NULL && !g_title[0])
            log_info("watch: no achievement %u in this set", g_id);
    }
    if (g_ach == NULL || g_ach->trigger == NULL)
        return;

    at += (size_t)snprintf(now + at, sizeof(now) - at, "%s",
                           g_ach->trigger->state < 8 ? state[g_ach->trigger->state] : "?");
    if (g_ach->trigger->measured_target)
        at += (size_t)snprintf(now + at, sizeof(now) - at, " measured %u/%u", g_ach->trigger->measured_value,
                               g_ach->trigger->measured_target);
    for (cs = g_ach->trigger->requirement; cs != NULL && at < sizeof(now) - 64;
         cs = (set == 0 ? g_ach->trigger->alternative : cs->next), set++) {
        const rc_condition_t *c;
        int k = 1;

        at += (size_t)snprintf(now + at, sizeof(now) - at, " |");
        for (c = cs->conditions; c != NULL && at < sizeof(now) - 32; c = c->next, k++) {
            if (c->required_hits)
                at += (size_t)snprintf(now + at, sizeof(now) - at, " %d:%u", k, c->current_hits);
            if (c->is_true & 2)
                at += (size_t)snprintf(now + at, sizeof(now) - at, " RESET-BY-%d", k);
            if (va < sizeof(vals) - 40 && c->type != RC_CONDITION_ADD_ADDRESS)
                va += (size_t)snprintf(vals + va, sizeof(vals) - va, " %d:%u%s%u%s", k, operand_value(&c->operand1),
                                       c->oper == RC_OPERATOR_NONE ? "" : oper_name(c->oper),
                                       c->oper == RC_OPERATOR_NONE ? 0 : operand_value(&c->operand2),
                                       (c->is_true & 1) ? "*" : "");
        }
        if (set > 0 && cs->next == NULL)
            break;
    }
    if (strcmp(now, g_last) == 0)
        return;
    memcpy(g_last, now, sizeof(g_last));
    log_info("watch %u: %s", g_id, now);
    log_info("  values (* true):%s", vals);
}

/* A memref in the notation of the watch, for the survey. */
void achwatch_describe(const void *memref, char *out, size_t n)
{
    describe_memref((const rc_memref_t *)memref, out, n, 0);
}
