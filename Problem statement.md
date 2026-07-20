# Systems Assignment – The Flaky Network

**Duration:** 120 minutes

---

# The Problem

A source produces one **160-byte frame every 20 milliseconds** (think live audio).

Frames must cross a network and be **played on a steady 20 ms clock** at the other end.

The network is intentionally unreliable. It may:

- Drop packets
- Delay packets by random amounts
- Reorder packets
- Deliver duplicate packets

Your task is to implement the **sender** and **receiver** programs in one of the following languages:

- C
- C++
- Go
- Rust

The goal is to make playout survive the unreliable network while introducing **as little additional delay as possible**.

This is the same tradeoff faced by real-world Internet real-time communication systems.

---

# Architecture

All communication happens over **127.0.0.1** using **UDP**.

```text
harness source
      |
   47010
      |
      v
YOUR SENDER
      |
   47001
      |
      v
    relay
      |
   47002
      |
      v
YOUR RECEIVER
      |
   47020
      |
      v
harness player

Optional feedback path:

YOUR RECEIVER
      |
   47003
      |
      v
    relay
      |
   47004
      |
      v
YOUR SENDER
```

---

# How the System Works

## Source

The harness source provides frame **i** at exactly

```
t0 + i × 20 ms
```

You **cannot transmit a frame early** because it has not yet been generated.

---

## Relay

The relay behaves like a hostile network.

It may:

- Drop packets
- Introduce jitter
- Reorder packets
- Duplicate packets

Both media packets and optional feedback packets pass through this relay.

---

## Player

The harness player evaluates frame **i** at

```
t0 + DELAY_MS + i × 20 ms
```

For a frame to count as successful, it must:

- Arrive on UDP port **47020**
- Be correct
- Arrive before its deadline

Otherwise it is considered a **miss**.

---

# Packet Formats

## Harness Format

Packets between the harness and your programs use:

| Field | Size |
|-------|------|
| Sequence Number (Big Endian) | 4 bytes |
| Payload | 160 bytes |

---

## Internal Wire Format

Between your sender and receiver
(ports **47001 / 47002 / 47003 / 47004**)

**You may design any packet format you like.**

---

# Provided Files

The assignment archive (`systems_handout.zip`) contains:

```
run.py
relay.py
endpoints.py
common.py
score.py
```

These are the **harness files**.

**Do NOT modify them.**

---

Baseline implementation:

```
sender.c
receiver.c
Makefile
```

These are yours to modify.

---

Practice network profiles:

```
profiles/
    A.json
    B.json
```

---

# Language Requirements

You may implement the solution in:

- C
- C++
- Go
- Rust

Notes:

- The supplied C baseline also compiles as C++.
- You may port it to Rust if desired.
- Your submission **must build using `make`**, producing:

```
./sender
./receiver
```

Using Cargo through a Makefile is acceptable.

---

# Environment Requirements

- Linux
- macOS
- WSL
- Python 3.10+
- C/C++ compiler or Rust toolchain

---

# Running the Baseline

```bash
make && python3 run.py --profile profiles/A.json --delay_ms 40
```

The baseline implementation will be **INVALID**, because every dropped packet results in a playout glitch.

---

# Scoring

A run is considered **valid** only if:

- Deadline miss rate ≤ **1%**
- Bandwidth overhead ≤ **2.0×** the raw stream

Among all valid runs, the winner is the one with the **lowest playout delay** (`delay_ms`).

---

## Deadline Miss Rate

Must satisfy

```
Miss Rate ≤ 1%
```

---

## Bandwidth Overhead

Measured as:

- Every byte passing through the relay
- Media packets
- Feedback packets
- Even packets that are later dropped

Constraint:

```
Overhead ≤ 2 × raw stream
```

---

## Playout Delay

The grading metric among valid solutions is

```
Lowest delay_ms wins.
```

---

# Hidden Evaluation

Your solution will be evaluated on **network profiles that you have not seen**.

These profiles differ in:

- Loss patterns
- Jitter behavior
- Packet ordering

Design for the **mechanism**, not for Profile A.

---

# Environment Variables

Your processes receive:

- `T0`
- `DURATION_S`
- `DELAY_MS`

These are provided through environment variables.

All processes are terminated automatically when the run ends.

---

# Design Questions

The assignment encourages you to think about the following.

### 1. Packet Loss

What does losing a packet cost when one frame is generated every 20 ms?

What are the only two broad approaches to handling losses?

---

### 2. Retransmission

A resend request and its reply must both traverse the unreliable network.

What latency does this introduce?

---

### 3. Forward Error Protection

Instead of retransmitting after a loss, what information could be sent **ahead of time**?

How much redundancy can the **2× bandwidth budget** afford?

---

### 4. Jitter Buffer

How large should the jitter buffer be for the measured delay spikes?

What happens when packet losses occur in bursts?

---

### 5. Systems-Level Concerns

In C, C++, or Rust:

- Who owns each buffer?
- Which fields require network byte order?
- Does the receive loop ever block at the wrong time?

---

# Deliverables

## 1. Source Code

Submit:

- Sender source
- Receiver source
- Makefile

Running

```bash
make
```

must produce

```
./sender
./receiver
```

---

## 2. RUNLOG.md

Include, for every experiment:

- Network profile
- `delay_ms`
- Miss percentage
- Bandwidth overhead
- What changed
- Why the change was made

This file is graded.

---

## 3. NOTES.md

Maximum **10 sentences**.

Include:

- Design overview
- The `delay_ms` to be graded
- What limitations remain

---

## 4. SUMMARY.html

Generated by your coding agent.

It should summarize:

- Overall architecture
- Design decisions
- System-level explanation
- Implementation details

---

# Rules

- Use only the **standard library** of your chosen language.
- No networking frameworks.
- Sender and receiver may communicate **only through the relay ports**.
- Harness files are replaced during grading.
- Modifying harness files has no effect.
- AI coding assistants are allowed.
- Final grading also includes a **5-minute discussion**.

---

# Suggested Timeline

## 0–10 minutes

- Build the project
- Run the baseline
- Test on Profiles A and B
- Understand why it fails

---

## 10–40 minutes

- Fix packet loss first
- Achieve a valid run using a generous delay
- Gradually reduce delay
- Make one change per run
- Record every experiment

---

## 40–55 minutes

- Stress test on Profile B
- Determine the lowest valid `delay_ms`
- Lock the configuration

---

## 55–60 minutes

Finish:

- `RUNLOG.md`
- `NOTES.md`

Record the final `delay_ms` to be graded.