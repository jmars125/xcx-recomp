# The co-op relay

A room usually lives in its creator's game, and the others have to reach that computer: its router has to pass a port on
([invite.md](invite.md)). A relay is a server on the internet that runs the room's hub ([hub.md](hub.md)) instead, so
that nobody has to open anything. Everyone connects out to it, the creator too.

The relay forwards what the members say to each other and can't read it: those datagrams are the pair links' of the
`dtls` backend ([transport.md](transport.md), "The `dtls` backend"). This page has what `relay` adds to that. The
game's side is `runtime/coop_relay.c` (the link to the server) and the relay parts of `runtime/coop_transport.c`. The
server is a program of its own, in the [xcx-coop-relay](https://github.com/TechnoOerba/xcx-coop-relay) repository.

## Using one

Everybody turns co-op on as for any room ([addon.md](addon.md)): `coop_addon = 1` and `online_mode = coop` or `hybrid`.
Whoever creates the room also needs a server's address and its key, in `xcx.ini`:

```text
coop_network = 2
coop_relay = a.b.c.d:port
coop_relay_key = the server's key
```

Friends need none of these three, only the invite. It holds the server's address, so it doesn't show the creator's.
`coop_players` sets the room's seats, as for the other rooms. `coop_port` and `coop_address` mean nothing here.

Without a usable address and key the create card fails, with the reason in the log. No other kind of room is made in its
place, because the friends could not join that one.

## Getting a server

The game has no server's address built in. Only whoever creates the room needs one, in one of two ways:

- **Somebody else's:** ask whoever runs it for its address and key.
- **Your own:** the [hosting guide](https://github.com/TechnoOerba/xcx-coop-relay/blob/main/docs/hosting.md) goes from
  an empty rented machine to a running server. It uses the ready-made
  [downloads](https://github.com/TechnoOerba/xcx-coop-relay/releases/latest) for Linux (x86-64 and ARM); there is one
  for Windows too. The server needs no game files. Whoever runs it chooses the key and gives it to the players who may
  open rooms.

## Who knows what

| Value | Who has it | What it is for |
|---|---|---|
| relay key | the server and those who may open rooms on it | keeps strangers from using somebody's server |
| room id, 80 random bits | everyone with the invite. It is never sent | makes the two values below |
| room name | also the server, and somebody on the way to it | what a joiner asks for the room by |
| link secret | also the server | the encrypted link of a joiner to the server |
| pair secret, 40 random bits | everyone with the invite. The server never gets it | the links between the members |

The name and the link secret come from the room id:

1. `slow` = PBKDF2 with HMAC-SHA-256: the id's 16 characters as the password, the salt `xcx co-op relay room 1` (without
   a closing zero), 100,000 rounds, 32 bytes. It takes 30 to 70 ms, so the transport's thread does it.
2. The name is the first 16 bytes of SHA-256 of `slow` and a byte 1.
3. The link secret is SHA-256 of `slow` and a byte 2.

The rounds are for somebody who saw a name and tries out ids on their own computer until one fits.

## What goes between a game and the server

**The game's datagrams** go openly beside the link to the server, as on `dtls`: `LINK` datagrams of the pairs, which the
hub forwards by their header.

**Control messages** ([hub.md](hub.md)) go through an encrypted link between that game and the server, the same
[link](link.md) that two members have. The game is 2 in it, the server 1 and also the "creator", and the generation is
the service that was asked for. A game never says a control message openly and takes none that comes openly.

**The relay's own messages** are `LINK` datagrams with `src` 0, `dst` 0, generation 0 and one part, which no hub
forwards. The first byte after the header says which one; numbers are little-endian.

| First byte | From | Then | Meaning |
|---|---|---|---|
| 1 `ASK` | game | service (1), nonce (8), cookie (8), name (16) | asks for a link. Service 1 joins the room of that name, 2 opens one (the name is zeros) |
| 2 `CHALLENGE` | server | nonce (8), cookie (8) | ask again with this cookie, which proves the game's address |
| 3 `GO` | server | nonce (8) | the server waits for the link to begin |
| 4 `NO` | server | nonce (8), reason (1) | 1 no such room, 2 busy, 3 no space or the name is taken, 4 not offered |
| 5 `OPEN` | game | capacity (1: `coop_players`), generation (2), nonce of its `HELLO` (8), name (16), link secret (32) | opens the room |
| 6 `OPENED` | server | that nonce (8) | the room is open |
| 7 `SEAT` | creator | peer id (1), seating number (1), generation (2), 1 or 0 (1) | whether that joiner's seat counts |
| 20 to 23 | both | | a record of the link |

`ASK`, `CHALLENGE` and `GO` go openly, `OPEN`, `OPENED` and `SEAT` in the link. `NO` comes either way: openly to an
`ASK`, in the link to an `OPEN` (with that one's nonce) or to a game that waited in vain for its room to open again
(with the nonce of its `ASK`).

## Opening a room

1. `ASK` with service 2, repeated every 500 ms; `CHALLENGE`; `ASK` with the cookie; `GO`.
2. The link comes up. Its secret is SHA-256 over `xcx co-op relay open 1`, a zero byte and the relay key.
3. `OPEN`, repeated every 500 ms; `OPENED`.
4. `HELLO` through the same link. The creator is peer 1, and its game shows the invite.

A game that has said `OPEN` and hears nothing, or loses its link, doesn't begin again: the room may be there, and its
name would be taken. It ends with `COOP_TP_NO_ANSWER`.

## Joining

1. `ASK` with service 1 and the room's name, and so on as above. The secret of this link is the room's link secret.
2. `HELLO` through the link, and `WELCOME`: a seat that waits. The server tells the creator of it.
3. The joiner begins its pair link with the creator, through the hub.
4. When that link is up, the creator says so with `SEAT`, and the hub seats the joiner. When it shows another pair
   secret, the creator says no and the seat is free again. The creator repeats `SEAT` every 250 ms until the hub's own
   messages show what came of it.
5. The joiner is in the room when the hub lists it **and** its own link with the creator is up. On `dtls` the first
   can't happen without the second, since the hub speaks through that link. Here a server could just say it.

Creating and joining on `relay` have 9/5 of `loss_ms`, 18 s, because either may take a second try. The card gives up after 20.

| What happens | What the game does | The room ends with |
|---|---|---|
| the server is busy (`NO` 2) | asks again after two seconds while there is time | `COOP_TP_RELAY_BUSY` |
| no such room | nothing more | `COOP_TP_NO_ROOM` |
| no space, or the name is taken | nothing more | `COOP_TP_RELAY_BUSY` |
| the server opens no rooms, or doesn't know the service | nothing more | `COOP_TP_RELAY_NO` |
| the link is refused | tries once more | `COOP_TP_RELAY_KEY` (create), `COOP_HUB_REFUSED` (join) |
| the link breaks off | tries again 500 ms after that try began, then 1, 2 and 4 seconds after | `COOP_TP_NO_ANSWER` |
| the link isn't up in `loss_ms`, or a joiner has no `WELCOME` by then | tries again while there is time | `COOP_TP_NO_ANSWER` |
| the creator refuses the seat | nothing more | `COOP_HUB_REFUSED` |

**What is said openly gets a second of doubt.** `NO`, `GO` and the TLS alert that says a secret is another one all come
before there is a key to protect them. Somebody on the way can read the nonce and make them up. So:

- An open `NO` counts when no `GO` came for a second. The game goes on asking meanwhile.
- It also goes on asking after a `GO`, until its link is up. A made-up `GO` therefore only makes it begin early.
- An open alert never reaches the link. It counts when the link isn't up a second later, and then the game tries once
  more: only a second refusal is believed.

Somebody who keeps sending damaged handshake records can still keep a game from joining, as can somebody who drops
everything.

**Each try is from a new port with a new nonce.** At the old port the server may still hold what is left of the try
before.

## What a server can do

Its operator sees the players' IP addresses, which of them share a room, and the sizes and times of what they send. They
can drop, delay and end. They can't read what the members say, change it, or speak as one of them.

A server that lies is met like this:

| It says | What happens |
|---|---|
| that a joiner is seated, though the creator never confirmed it | the joiner waits for its own link with the creator |
| that two joiners are each other's creator | their link is refused: the creator's id is part of its password ([link.md](link.md)) |
| that a joiner is the creator, or the creator a joiner | that `WELCOME` is not taken |
| that somebody joined | the game hears of them once the link with them is up, which takes the pair secret |

**Guessing the pair secret.** A server can tell any game of the room that somebody joined, and be that somebody: each
pair link the game begins is one try at the secret. So each game counts the links it began that never came up, whoever
they were for. After 8 it begins one a second. With four games in the room all the secrets would take a server some
8,700 years. A player who joins again starts a new count: 8 more for a server that keeps sending somebody away. A
`coop_secret` that is always the same gives a server more time than one evening's.

What a member says of the room through a pair link doesn't count either: here the hub is no member's. Nor does it count
as hearing from the hub. A game whose own link to the server went dead leaves the room after `loss_ms`, even if the
others' messages still arrive.

**The relay key is shared.** Somebody who has it and sits on the creator's way to the server can pose as the server.
They learn the room's name and link secret, and can disturb the room, but not read it.

**Somebody who only has the room id** and not the pair secret gets a seat that waits, never one that counts.

## What is not here yet

- When the creator leaves, the room ends for everyone. Letting another member go on with it is a later step of issue
  #396; the server can already keep a room for that.
- There is no list of servers and no public one.
- It has not been tried between two computers with the game running.

## Test

`tests/coop_transport_test.py` runs the transport's check on `relay` too, with the small server of
`tests/coop_relay_server.h`: the same hub and link, one room, no limits, inside the check's own thread. The room tests
are those of the other backends, and so are the reader on the way, the bad networks and the cut. Its own cases are each
answer of the server and the lies above, a lost `OPENED` and a lost `SEAT`, made-up `NO`s, `GO`s and alerts, links that
break off, guesses at the pair secret, a refused seat that is taken again, a member that speaks for the hub, and a
server at another address. The server's copies of the name, the link secret and the key's secret are written out, so a
game that derives others gets no link.
