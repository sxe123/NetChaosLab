# Trace files and deterministic event replay

NetChaosLab writes traces as JSON Lines (JSONL): one independent JSON object per record. The format is observational and intentionally records packet metadata rather than payload contents.

## Example record

```json
{"kind":"submitted","time_ns":0,"packet_id":1,"source":100,"destination":200,"sequence":7,"payload_size":128,"detail":""}
```

Every record contains exactly these fields:

| Field | Type | Meaning |
| `kind` | string | `submitted`, `dropped`, `queued`, `duplicated`, `corrupted`, `delivered`, or `rejected`. |
| `time_ns` | signed integer | Virtual timestamp in nanoseconds. Negative values are valid when an embedding application uses a negative virtual start time. |
| `packet_id` | unsigned integer | Application packet identifier. |
| `source` | unsigned 32-bit integer | Source endpoint ID. |
| `destination` | unsigned 32-bit integer | Destination endpoint ID. |
| `sequence` | unsigned 32-bit integer | Application sequence number. |
| `payload_size` | non-negative integer | Payload length in bytes; the bytes themselves are not stored. |
| `detail` | string | Short event-specific explanation. JSON escapes and Unicode surrogate pairs are decoded by the reader; raw text must be valid UTF-8. |

The reader rejects overlong encodings, isolated UTF-8 continuation bytes, encoded surrogate code points, truncated sequences, and code points above U+10FFFF. The writer validates all `detail` strings before writing any records, so it cannot emit malformed UTF-8 JSONL.\n\nThe writer emits records in trace-callback order. Do not sort the file by timestamp: a delivery callback can be emitted after a later send callback while carrying an earlier virtual delivery timestamp. Record order and event timestamps are separate pieces of information.

## CLI replay

```bash
# Print per-kind counts and the virtual-time range.
netchaos-cli --replay-trace run.jsonl

# Write a canonical JSONL copy.
netchaos-cli --replay-trace run.jsonl --replay-output normalized.jsonl

# Emit each recorded event as JSONL on stdout; send the summary to stderr.
netchaos-cli --replay-trace run.jsonl --replay-verbose > replayed-events.jsonl
```

Replay walks the stored records in their original order, without wall-clock sleeps. The output option rewrites the parsed events using the canonical writer. The verbose mode keeps stdout machine-readable JSONL; the summary is written to stderr.

## C++ API

```cpp
const auto events = netchaos::read_jsonl("run.jsonl");
netchaos::TraceReplay replay{events};

while (const auto* event = replay.next()) {
    inspect(*event);
}

replay.rewind();
```

`read_jsonl(std::istream&)` and `read_jsonl(path)` reject malformed JSON, missing/unknown/duplicate fields, invalid event kinds, fractional numbers, and values outside the target integer ranges. Blank lines are ignored. A final record does not need a trailing newline.

To bound memory use, the reader accepts files up to 64 MiB, lines up to 1 MiB, and at most 1,000,000 records. The stream overload enforces the same limits even when the input is not a regular file.

## What replay does not do

A trace does not store payload bytes or enough application state to reconstruct the original packets. Replay is therefore suitable for event-history inspection, offline tooling, and deterministic regression assertions over the recorded callbacks. It does not rerun the random fault model, recreate packets, or prove that an application would produce the same response to those packets.
