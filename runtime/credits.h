// Who built what (runtime/credits.c): the credit lines beside the settings rows (runtime/cfg_rows/*.inc, CFG_CREDIT and
// CFG_CREDIT_PARTS), the credit an add-on gives for a value it serves, and the people and projects of the Credits tab
// (runtime/credits.inc). The F1 menu shows a row's credit under its description (ui/option_rows.cpp, credit_text) and
// the people on the Credits tab (ui/credits_page.cpp). runtime/cfg_rows/README.md, "Credits", says how to credit a new setting.
#pragma once
#include <stddef.h>

typedef struct {
    const char *key;        // the setting, without XCX_
    const char *value;      // one of its values, or NULL for the whole row
    const char *by;         // GitHub names joined by "|", the first the lead; NULL for a value credited as parts
    const char *based_on;   // the project the code came from, or NULL
    const char *parts;      // other values of the row joined by "|" whose credits this value's is (Hybrid), or NULL
} Credit;

// The credit shown for key (with or without XCX_) at value: value's own (an add-on's first, then its credit line),
// else the row's; NULL when the row has none. value NULL or "": the row's.
const Credit *credit_find(const char *key, const char *value);
// An add-on serving a value of a row gives the credit for it, over the value's own credit line (online_route.c: the
// co-op add-on for Online mode's Co-op). by: GitHub names joined by "|", copied: at most CREDIT_NAMES_MAX names, each
// under CREDIT_NAME_MAX bytes, all under CREDIT_BY_MAX (tools/credits.py checks the row files against the same); any
// other is logged and not kept, as is one with no name at all. Kept for the run, also when the add-on is later let go
// (online_route_close, which pins Online mode at Off). Called before the menu first draws; at most 8 such credits.
enum { CREDIT_BY_MAX = 128, CREDIT_NAMES_MAX = 16, CREDIT_NAME_MAX = 40 };
void credit_set(const char *key, const char *value, const char *by);

// The words of a credit line, in the menu's language: added "Added by %s", part "%s by %s" (the value's name, the
// names), based " · based on %s", last " and " (before the last name), sep ", " (between the others).
typedef struct { const char *added, *part, *based, *last, *sep; } CreditWords;
// key's credit line at value into out (cap bytes, always terminated), each person by the name they go by
// (CREDIT_CONTRIBUTOR_AS), else their GitHub name: the value's own credit with its name, a value
// credited as parts with each credited part one after the other (" · " between), else the row's; "" when there is
// none. name(value, ctx) gives a value's shown name (NULL: the value itself). Returns strlen(out).
size_t credit_text(const char *key, const char *value, const char *(*name)(const char *value, void *ctx), void *ctx,
                   const CreditWords *w, char *out, size_t cap);

// The Credits tab's people and projects (runtime/credits.inc), in their order; each returns 0 past the end.
typedef struct {
    const char *name;       // as the tab shows it
    const char *github;     // their GitHub name where name is another one (CREDIT_CONTRIBUTOR_AS), else NULL
    int at;                 // for credit_detail
} CreditPerson;
int credit_collaborator(int i, CreditPerson *out);
int credit_contributor(int i, CreditPerson *out);
int credit_project(int i, const char **project, const char **by, const char **what);

// What a person did, line by line: a topic's heading, then its items; earlier work, which something else has replaced
// since, comes last.
enum { CREDIT_KIND_TOPIC, CREDIT_KIND_ITEM, CREDIT_KIND_EARLIER };
typedef struct {
    int kind;
    const char *text;       // the heading, or what they built
    const char *version;    // the first release that had it ("0.3.0"); earlier work: the ones that did ("0.1.6 to 0.2.1"); NULL for a topic
    const char *after;      // earlier work: what took its place, else NULL
} CreditDetail;
int credit_detail(const CreditPerson *p, int i, CreditDetail *out);
