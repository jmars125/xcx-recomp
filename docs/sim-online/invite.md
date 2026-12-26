# The co-op invite

An invite is the text a player sends a friend so that the friend's game finds the room and gets in. It is the passcode
of a room between computers ([addon.md](addon.md)); a room on one computer keeps its port as the passcode. The code is
`runtime/coop_invite.c` (`coop_invite.h`), which only turns text into its parts and back.

```text
D7Q2M-9XKDS-C0722-B150Y-W      the room with the secret 7Q2M9XKD at 203.0.113.9, port 24872
R7Q2M-9XKDS-C0722-B92G0-12345-6789A-BCDEF-AP      the same secret; the room 0123456789ABCDEF of the relay
                                                  server at 203.0.113.9, port 26900
```

| Part | Characters | Holds |
|---|---|---|
| kind | 1 | `D`, `E`, `F`: a room in the creator's game, at one, two or three addresses. `R`: a room at a relay server, with that one's address |
| secret | 8 | 40 random bits, what the pair links prove ([link.md](link.md)) |
| addresses | 10, 20 or 29 | IPv4 address and port of each, 48 bits |
| room id | 16 | 80 random bits, only with `R`: what the room's name at the relay is made from ([relay.md](relay.md)) |
| check | 2 | notices any one wrong character, and any two neighbours swapped |

With a hyphen after every fifth character that is 25, 37 or 47 characters, 44 for a room at a relay; the cards take 64.
The letters `I`, `L`, `O` and `U` are not used. Reading takes either case, hyphens and spaces anywhere, `O` for `0` and
`I` or `L` for `1`. The first character is a letter, so an invite is never taken for a port. The other letters are free
for kinds to come.

**The addresses.** Of a room at a relay, the server's alone: the creator's own is not in the invite. Otherwise those of
the setting `coop_address`, then this computer's own on its network. The joining game says `HELLO` at all of them and
stays with the first that answers ([transport.md](transport.md)), so one invite serves a friend in the same house and
one across the internet.

**Who has the invite can join, and can read the addresses in it.** It is for friends, not for a public page. The log
never holds it, and "Copy system info" and the `xcx.ini` in a bug report show the settings it is made from only as `(set)`.
Without `coop_secret` every room has a new secret, so an old invite is worth nothing.

**The internet.** The creator's port has to be reachable: the router passes the UDP port `coop_port` on to the
computer, and `coop_address` is the router's public address. On a private network (a VPN), `coop_address` is the
computer's address there. Nothing here asks a router for anything yet. A room at a
relay needs none of this.

## Test

`tests/coop_invite_test.py` builds `tests/coop_invite_check.c` at `-O0` and `-O2`: 3,000 invites of the four kinds there
and back, also as a player may type them; every wrong, missing and doubled character and every swap up to 29 places
apart in 80 invites; two million random texts; what is refused when writing; the settings' addresses and secret; the two
invites above, character by character.
