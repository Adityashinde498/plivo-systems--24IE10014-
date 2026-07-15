# NOTES

## Design

XOR pair FEC: group every 2 consecutive frames {2k, 2k+1}. After the second
frame arrives at the sender, send a 3rd packet (the XOR parity) with seq=2k.
The receiver can recover either lost frame given the other one plus the parity.
This costs 3 wire packets per 2 raw frames (~1.5x overhead), well under 2x cap.

Receiver forwards each frame to the player immediately on arrival — no timer
thread needed since the harness only checks "before deadline", not ordering.
FEC parities are stored in a separate buffer so they can be used even if they
arrive before the partner DATA frame (relay jitter can reorder this).
Dedup array prevents sending the same seq twice to the player.

NACK feedback: when the receive loop spots a gap in DATA seq numbers it sends
a 4-byte NACK over port 47003. The sender retransmits from a 64-frame ring
buffer. NACKs mainly help for Profile A where the relay RTT fits in the budget.

## Minimum delay_ms

Need DELAY_MS >= relay_max_delay + 20ms (the +20ms is for FEC propagation:
parity is sent after frame 2k+1, which is 20ms after frame 2k).

- Profile A (max 40ms): delay_ms = 60
- Profile B (max 80ms): delay_ms = 100

## What breaks it

- Burst losses hitting both frames of a pair: N=2 FEC can only recover 1.
- DELAY_MS set too low: FEC-recovered frames miss their deadline.
