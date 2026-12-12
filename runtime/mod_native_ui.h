// Copied native UI requests from a mod: the features it asks for and which of its actions each add-on handler
// runs. No guest or controller pointer enters the registry.
#pragma once
#include "host.h"
#include <stddef.h>
#include <stdint.h>
enum { MOD_NATIVE_ADDON = 1 };
enum { MOD_NATIVE_QUICK_ASSIGNMENT, MOD_NATIVE_PLAY_WITH_FRIENDS, MOD_NATIVE_CREATE_PRIVATE, MOD_NATIVE_PLAY_PRIVATE,
       MOD_NATIVE_OPTIONS,                       // the four squad screen cards; then the add-on's leave handler
       MOD_NATIVE_LEAVE = MOD_NATIVE_OPTIONS, MOD_NATIVE_ACTIONS };
typedef struct {char owner[65]; unsigned features; char action[MOD_NATIVE_ACTIONS][65]; uint64_t epoch;} ModNativeUi;
void mod_native_ui_reset(void);
void mod_native_ui_support(int available);
// NULL on success, otherwise "unsupported" (wrong build or not enabled), "full" (another mod holds the slot, or this mod already
// holds one of the requested features) or "unavailable" (the registry was invalidated). The same mod may register again for
// features it does not hold yet: the actions and features are added.
const char *mod_native_ui_register(const ModNativeUi *request);
// The features of the registered request, readable without a lock from the guest UI thread; 0 when none.
unsigned mod_native_ui_features(void);
// Submits the action bound to a squad screen card (0-3) or the add-on's leave handler (MOD_NATIVE_LEAVE) as a native intent.
// 1 if the mod accepted it.
int mod_native_ui_confirm(unsigned option);
// The same with what the player typed (the join passcode, a valid passcode), delivered to the action as the event's field `text`; NULL for none.
int mod_native_ui_confirm_text(unsigned option, const char *text);
void mod_native_ui_invalidate(void);
// 1 when the healthy registered mod binds an action to the option; readable from the guest UI thread.
int mod_native_ui_has_action(unsigned option);
// What the mod reported after its action ran: the guest UI thread starts a wait with _begin (it returns the wait's number and opens it;
// a new wait replaces the one before), the mod answers with _report (only the registered owner may), and the UI thread reads the answer
// with _result and closes the wait with _end (it returns the final answer, or MOD_NATIVE_PENDING when none came). A report is accepted
// only while its wait is open and has no answer yet, so each wait takes one answer. `wait` in the report calls is the number _begin
// returned, which the card's action carries (the Lua event's `wait`); a report with wait 0 is refused. A failure may carry the text of the
// message window to show (see runtime/message_text.h): 1 to MOD_NATIVE_TEXT_MAX characters, printable ASCII or a newline.
enum { MOD_NATIVE_PENDING, MOD_NATIVE_OK, MOD_NATIVE_FAILED, MOD_NATIVE_TEXT_MAX = 75, MOD_NATIVE_TOAST_MAX = 46 };
unsigned mod_native_ui_begin(void);
unsigned mod_native_ui_end(void);
int mod_native_ui_report_message(const char *owner, unsigned wait, unsigned status, const char *text); // text only with FAILED, may be NULL
int mod_native_ui_text_valid(const char *text);
unsigned mod_native_ui_result(void);
void mod_native_ui_message(char *out, size_t cap); // the text of the last report, "" when it had none
// A passcode: 1 to ONLINE_ADDON_PASSCODE_MAX (host.h) letters, digits or hyphens. 1 when valid.
int mod_native_ui_passcode_valid(const char *passcode);
// A toast with the mod's own words (1 to 46 printable ASCII characters, one line), shown by the game's own toast while Squad
// Select is open. Only the registered owner may ask; 1 when accepted. The guest UI thread takes the waiting text (the latest
// request wins) with _take_toast, which returns 1 once per accepted text.
int mod_native_ui_toast_valid(const char *text);
int mod_native_ui_toast(const char *owner, const char *text);
int mod_native_ui_take_toast(char *out, size_t cap);
// Called after a native intent is queued so the mod worker runs it without waiting for its idle poll; NULL clears.
void mod_native_ui_set_wake(void (*callback)(void));
// host.online.register_addon: registers the mod (request.owner, MOD_NATIVE_ADDON, and the actions of create, join, friends and leave in
// action[MOD_NATIVE_CREATE_PRIVATE, _PLAY_PRIVATE, _PLAY_WITH_FRIENDS, _LEAVE]) like mod_native_ui_register, then fills an OnlineAddon
// (host.h) and passes it to online_addon_register. Its handlers (create, join, friends: 2 = pending, 0 = the mod does not accept
// the action; leave) hand the card to the mod's action. options has one bit per mapped card; name is a static copy of the package id.
// NULL when accepted, else the errors of mod_native_ui_register or "refused" (an add-on already registered, or the Online mode already
// applied); a refusal takes the add-on's part of the registration back.
const char *mod_native_ui_register_addon(const ModNativeUi *request);
// An answer from runtime code (the card hooks, or a native add-on), accepted while online_addon() is registered and a wait is open: no
// Lua owner or epoch is involved (the Lua report keeps its owner check). wait is the number of the wait it answers, 0 for the open one
// (online_addon_report in host.h has no number to hand back). status is MOD_NATIVE_OK or MOD_NATIVE_FAILED; text, only with FAILED, may
// be NULL (see mod_native_ui_report_message). 1 when accepted. A native add-on's toast is online_addon_toast (host.h).
int mod_native_ui_addon_report(unsigned wait, unsigned status, const char *text);
