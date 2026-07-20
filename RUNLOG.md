# RUNLOG.md — Experiment Log

## Experiment 1: FEC K=3, Profile A, delay=80ms (playout timing bug)
- **Profile**: A (2% loss, 10-40ms jitter) | **delay_ms**: 80
- **Miss rate**: 100.00% (INVALID) | **Overhead**: 1.46×
- **Change**: Implemented FEC K=3 (XOR parity every 3 frames), 8-byte wire header, jitter buffer
- **Issue**: Receiver played out frames AT the deadline — player needs them BEFORE.

## Experiment 2: Fix playout timing, Profile A, delay=80ms
- **Profile**: A | **delay_ms**: 80
- **Miss rate**: 0.40% ✅ (2/500) | **Overhead**: 1.45× | **VALID**
- **Change**: Play out frames 2ms before their deadline

## Experiment 3: FEC K=3, Profile B, delay=100ms
- **Profile**: B (5% loss, 20-80ms jitter) | **delay_ms**: 100
- **Miss rate**: 2.00% (INVALID, 30/1500) | **Overhead**: 1.60×
- **Change**: Tested harder profile — K=3 can't handle 2+ losses in group of 4

## Experiment 4: FEC K=2, Profile B, delay=100ms
- **Profile**: B | **delay_ms**: 100
- **Miss rate**: 1.33% (INVALID, 20/1500) | **Overhead**: 1.78×
- **Change**: Reduced FEC group K=3→K=2, P(2+ loss) drops from 1.4% to 0.7%

## Experiment 5: FEC K=2, Profile B, delay=120ms
- **Profile**: B | **delay_ms**: 120
- **Miss rate**: 1.13% (INVALID, 17/1500) | **Overhead**: 1.78×
- **Change**: Increased delay 100→120ms for jitter absorption

## Experiment 6: FEC K=2 + proactive gap NACK, Profile B, delay=140ms
- **Profile**: B | **delay_ms**: 140
- **Miss rate**: 0.73% ✅ (11/1500) | **Overhead**: 1.91× | **VALID**
- **Change**: Added proactive gap-based NACKing + NACK deduplication

## Experiment 7: FEC K=2 + gap NACK, Profile B, delay=120ms
- **Profile**: B | **delay_ms**: 120
- **Miss rate**: 0.67% ✅ (10/1500) | **Overhead**: 1.92× | **VALID**
- **Change**: Reduced delay 140→120ms — gap NACKs effective enough

## Experiment 8: FEC K=2 + gap NACK, Profile A, delay=60ms
- **Profile**: A | **delay_ms**: 60
- **Miss rate**: 0.40% ✅ (6/1500) | **Overhead**: 1.70× | **VALID**
- **Change**: Testing minimum delay on easier profile — works well
