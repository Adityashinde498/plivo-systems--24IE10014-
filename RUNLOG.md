# RUNLOG

All runs used `make clean && make && python3 run.py ...` from the handout directory (WSL/Linux).
Profile A = 2% loss, 10–40 ms delay; Profile B = 5% loss, 20–80 ms delay.

---

## Experiment 1 — Baseline (naive forward, no FEC)

- Profile: A
- delay_ms: 40
- Change: None (original sender.c / receiver.c)
- Miss %: ~2%
- Overhead: 1.03×
- Result: INVALID (misses exceed 1%)
- Why: Every dropped packet is a miss. No recovery mechanism.

---

## Experiment 2 — XOR Pair FEC, Profile A

- Profile: A
- delay_ms: 60
- Change: Rewrote sender (XOR N=2 FEC + NACK ring buffer) and receiver
  (FEC parity buffer, immediate delivery, gap NACK)
- Miss %: 0.60%  (9 / 1500 frames)
- Overhead: 1.60×  (up 383130B, feedback 284B)
- Result: **VALID**
- Why: FEC pair recovers single-packet losses. Residual misses only when both
  frames in a pair are dropped (p² ≈ 0.04%). NACKs help when RTT < budget.

---

## Experiment 3 — XOR Pair FEC, Profile B

- Profile: B
- delay_ms: 100
- Change: Same sender; receiver now stores FEC parities to handle high jitter
  (relay can deliver FEC before the partner data frame at 20–80 ms delay).
- Miss %: 0.60%  (9 / 1500 frames)
- Overhead: 1.75×  (up 417780B, feedback 1164B)
- Result: **VALID**
- Why: Storing FEC parities and retrying on each DATA arrival fixed the
  "FEC-before-partner" reorder issue that caused 2.13% misses without it.

---

## Summary

| Profile | delay_ms | Miss % | Overhead | Result |
|---------|----------|--------|----------|--------|
| A       | 60       | 0.60%  | 1.60×    | VALID  |
| B       | 100      | 0.60%  | 1.75×    | VALID  |

**Grade delay: 60 ms (Profile A) / 100 ms (Profile B)**
