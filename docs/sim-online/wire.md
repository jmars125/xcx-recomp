# The co-op datagram

Every datagram that co-op sends, between two games or between a game and the hub, starts with the same 16-byte
header. This page is for whoever writes a transport backend, the hub or a tool that reads captures. The code is
`runtime/coop_wire.c` (`coop_wire.h`); the plan it belongs to is issue #396.

The hub that forwards these datagrams is in [hub.md](hub.md); the transport that sends and receives them is in
[transport.md](transport.md). The game itself sends none yet: nothing in it calls the transport.

## The header

Little-endian.

| Bytes | Field | Meaning |
|---|---|---|
| 0-1 | version | `COOP_WIRE_VERSION`, 1. A datagram of another version is dropped |
| 2 | kind | 1 `CONTROL` (between a peer and the hub), 2 `CARRIER` (one of the game's own packets), 3 `STATE` (a message of the co-op adapter), 4 `LINK` (key setup between two peers). Other values are dropped |
| 3 | flags | low 4 bits: the room key number of a datagram to all, 0 for none; the high 4 bits are 0 |
| 4 | src | the sender's peer id |
| 5 | dst | the receiver's peer id; 0 is every other member |
| 6-7 | generation | the room's session generation |
| 8-11 | sequence | counts the sender's datagrams. Part `p` of a split message has the first part's sequence plus `p` |
| 12-13 | split id | the same in every part of one message |
| 14 | part | which part this is, from 0 |
| 15 | parts | how many parts the message has, 1 to 16 |

`coop_wire_put` writes a header and `coop_wire_get` reads a datagram. Both refuse the same headers (another version,
an unknown kind, high flag bits, no parts or more than 16, a part number past the last), so a header that was read can
always be written again.

The codec doesn't judge `src`, `dst` or the generation. Who may send what to whom is the hub's rule and, between two
games, the receiving transport's: the header travels outside a pair's encryption, so a receiver takes the sender from
the link a datagram arrived on, never from `src`.

## Splitting

The game fills each of its packets to the capacity its network backend states, 1,400 bytes today, and the fullest size
class is the most common one. About 1,200 bytes cross any internet path in one piece. So a transport with a 1,200-byte
budget sends a quarter to a half of the game's packets as two datagrams (24 to 64 % of them were 1,088 bytes or
longer in the sessions measured for #396). This is the one place that figure is kept.

`coop_wire_split(header, message, size, budget, emit, context, next_sequence)` sends a message as datagrams of at most `budget` bytes,
header included:

- A message that fits goes as one datagram, part 0 of 1.
- A longer one goes as equal parts with a shorter last one, at most 16, each with the full header: the same split id,
  its part number, and a sequence that counts up from the caller's by one per datagram.
- A message longer than 4,096 bytes (`COOP_WIRE_MESSAGE_MAX`), or one that would need more than 16 parts at that budget,
  is refused whole: nothing is sent.

The sender picks a new split id for each message it splits, counting up; it comes round after 65,536 messages, which
the joiner allows for (below).

**The next sequence.** The split reports the sender's next free sequence in every case: unchanged when the message was
refused whole, one past the last part when all went out. When the transport stops taking datagrams in the middle, the
split returns 0 and the next free sequence is one past the datagram that was refused, since part of it may have left.
A sender that continues from that number never uses a sequence twice.

## Joining

A receiver keeps one `CoopWireJoin` per remote peer and hands it every datagram from that peer's link
(`coop_wire_join`). A message that came in one datagram is returned as it is. Parts are kept until the last one is
there, in any order of arrival. While its message is unfinished, a part that arrives again is ignored, whatever its
size.

**The joiner is no replay filter.** Once a message is delivered its slot is free: late copies of its parts begin a
new message, and with all of them that message is delivered a second time. A message in one datagram is delivered as
often as it arrives. Dropping repeats is each backend's replay rule (below), before the joiner.

What a joiner guarantees:

- **No delivered message is longer than 4,096 bytes**, whether it came in one datagram or in parts. A longer one is
  refused.
- **A lost part costs its message, nothing else.** A joiner holds four unfinished messages. A fifth replaces the
  oldest, and what is left of a message is dropped once its sender's sequence is 1,024 datagrams (`COOP_WIRE_STALE`)
  away from it, in either direction. For that the joiner is handed every datagram of the sender, split or not. The
  game's packets have their own acknowledgements and resends, so the transport doesn't resend parts.
- **Parts of two messages are never joined into one.** Parts belong together when split id, kind, generation and part
  count match and each part's sequence is the first part's plus its part number; a part that differs in one begins
  another message. So when the split id comes round again, a part of the new message doesn't complete what is left of
  an old one: their sequences differ.
- **A refused part costs no other message its slot.** A part is checked before it takes a slot, so a part that is
  refused as the first of its message evicts nothing.
- **Parts no sender of this code makes** are refused and their message dropped: an empty part, two different sizes
  among the parts in front of the last, a last part longer than the others, parts that add up to more than 4,096 bytes.

## What the codec leaves to the transport

- **Whether the header is the sender's.** The joiner believes the header it is given. On `loopback` that is the
  sender's own. A backend whose datagrams pass through a hub someone else runs has to protect the header's fields
  along with the payload (kind, generation, sequence, split id, part and parts), or a forwarder could relabel a part
  of one message as a part of another. That belongs to the `dtls` backend (step 5a of #396).
- **Which datagrams reach a joiner at all:** the sender is the link a datagram arrived on, a datagram of another
  generation is dropped before the joiner, and each backend states its replay rule.
- **Counting.** The transport keeps one sequence and one split id per destination and continues the sequence from the
  number the split reports. "To all" (`dst` 0) is a destination of its own with its own two counters, and a receiver
  keeps a second `CoopWireJoin` per remote peer for that peer's `dst` 0 datagrams. One joiner must never see two
  counters of one sender: early in a session both are near 0, and a two-part message to all and a two-part message
  to one peer could carry the same split id, first sequence and kind and join into one; later, 1,024 apart, each
  stream would drop what is unfinished in the other. The transport sends `STATE` to all (`coop_tp_send` with `dst` 0).

## Testing

`python tests/coop_wire_test.py` builds `tests/coop_wire_check.c` with `runtime/coop_wire.c` at `-O0` and `-O2` and
runs it: the header's bytes, every refusal, splits at budgets from 17 bytes to roomy, the next sequence after a split
that was refused, completed or stopped at each part, and joins in order, reversed, repeated, with a part lost, with
more unfinished messages than slots, with two senders using one split id, with a message of 4,096 bytes and of one
more, with a split id used again while an old message is unfinished, and with a sender 1,023 and 1,024 datagrams on.
It needs no game files and runs in the PR checks on Linux and Windows.
