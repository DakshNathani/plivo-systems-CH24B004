# NOTES.md

## Design Overview
The solution uses XOR-based Forward Error Correction (FEC) with K=2 grouping: every 2 consecutive frames produce 1 parity packet, giving 1.5× base bandwidth overhead. The receiver maintains a jitter buffer indexed by sequence number, performs FEC recovery when exactly 1 original is missing from a group, and plays out frames 2ms before their deadline using precise `clock_gettime` timing. A proactive gap-based NACK mechanism detects missing sequence numbers as soon as a gap is observed and sends 4-byte retransmit requests via the relay feedback path, giving retransmissions maximum time to arrive. The sender keeps a ring buffer of 4096 recent packets for retransmission. FEC was chosen over pure retransmission because the relay RTT (40–160ms) often exceeds the 20ms frame interval. All memory is statically allocated — no malloc/free needed. The combination of FEC + proactive NACK achieves ≤0.67% miss rate on Profile B and ≤0.40% on Profile A.

## Grading Delay
`delay_ms = 120`

## Limitations
XOR FEC recovers only 1 loss per group of 3 packets; burst losses affecting 2+ packets in the same group require NACK retransmission which may arrive too late or be dropped itself. Hidden profiles with correlated burst losses or higher loss rates may challenge the 1% miss cap. The playout delay is fixed and does not adapt to observed network conditions at runtime.
