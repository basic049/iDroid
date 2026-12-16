# Command-buffer walk diagnostics

The optional `reims-vgpu/walk-trace` Cargo feature attributes the host work between taking a
Metal command buffer and committing it: eligibility, setup, range walking, render-pass hints,
name prescan and finalization. It also records the existing parallel-walk gates and the first
rejection seen by the existing eligibility scan. It adds no second scan and changes no
eligibility decision, event wait, part boundary or commit order.

Use it to distinguish expensive preparation or finalization from a range that might benefit
from parallel recording. An absent `cbpar` alone cannot distinguish a rejected stream from a
later platform refusal or helper take-back. Guest event opcodes and host-added timeline waits
also have different meanings; the denial record identifies an actual guest-opcode rejection.

## Enable a diagnostic build

The feature is absent from the default feature set and from `scripts/build-gpu.sh`. In the
reims-vgpu working copy prepared by `scripts/gpu-sources.sh`, add it explicitly to the
library build (with the normal Android NDK/linker environment):

```sh
cargo rustc --release --target aarch64-linux-android -p reims-vgpu-c --lib \
    --crate-type cdylib --no-default-features \
    --features reims-vgpu-c/vulkan,reims-vgpu/walk-trace \
    -- -C link-arg=-Wl,-soname,libreims_vgpu.so
```

Load that library with `gpu-host --env REIMS_VGPU_TRACE=/writable/path/library.trace`.
The existing trace writer creates the file; choose a path writable by the host. In the app,
put the `--env` option and its value on separate lines in `files/gpu-host.args`, as described
in [the GPU guide](../../gpu/README.md). The environment variable alone does not add these
records to an ordinary library.

Without the Cargo feature, the probe types, state fields, counters and timing sites compile
out. With the feature but without an active `REIMS_VGPU_TRACE` writer, phase probes read no
clock; diagnostic bookkeeping is still compiled in. This is a measurement build, not a
performance setting.

## Records

Records use the existing `timestamp thread kind values...` text format. Join command-buffer
records by queue and sequence number; helper twins carry the same diagnostic identity.

| Kind | Values after kind |
| --- | --- |
| `cbphase` | queue, seqno, phase, bytes, elapsed_ns |
| `cbgate` | queue, seqno, video_ordered, held, behind_held, has_context, can_split, has_cuts, outstanding, in_flight |
| `cbnames` | queue, seqno, names_read, queued_lookups, recent_misses, batch_calls_including_final |
| `cbdeny` | reason, arg1, arg2 |

`cbdeny` has no command-buffer identity: correlate it to the enclosing `cenc`/`cbgate` on the
same owner thread. `cbgate` describes the existing parallel-walk decision; it is not an
independent proof that the platform made parts or that a helper recorded work.

| Phase | Span |
| --- | --- |
| 0 | Eligibility, including the video turn wait when present |
| 1 | `walk_begins` setup |
| 2 | `walk_range`, including pipeline waits and intermediate serial part commits |
| 3 | Final commit closure, including completion/submission handler registration |
| 4 | Per-render-pass hint scan |
| 5 | `find_named` prescan |
| 6 | Post-walk finalization through cache finish and final commit |

Phase 5 is inside 1; 4 is inside 2; 3 is inside 6. Do not add all phase totals. Parallel
phase-2 spans overlap: use interval unions or per-thread totals and the existing `cbpar` and
`cbdeal` records for attribution. Phase 2 is not pure opcode CPU time and phase 3 is not just
a Vulkan API call. RAII phase timers also emit when a scope exits with an error.

Name counts are not unique-object counts. Queued lookups can include duplicate names; recent
misses mean misses in the small recent-name filter. Batch calls include the final, possibly
empty `find_all` call and are not a measured lock-acquisition count.

| Denial reason | Meaning | arg1, arg2 |
| --- | --- | --- |
| 0 | Size or room threshold | op bytes, maximum chunks |
| 1 | Rate map | byte offset, opcode tag |
| 2 | Explicitly excluded ICB/residency operation | byte offset, opcode tag |
| 3 | Unsupported group/opcode, including compute, event or video | byte offset, opcode tag |
| 4 | Too few cuts/encoders | cut count, encoder count |

Only the first rejection encountered is emitted; it does not qualify the remaining stream.
Malformed header/pass parsing can return without `cbdeny`. Even with `has_cuts=1`, part
precreation can fail or the owner can take back helper work; consult `cbpar`, `cbdeal` and
phase-2 spans. Serial splitting is separate from parallel/dealt walking.

## Measurement limits

Trace writing and the per-render-pass phase record add observer cost. Nested parent spans
include that cost. Keep captures short, select queue identities from each capture, and use
matched feature-off runs for frame-rate or wall-time comparisons. Aggregate command-buffer
spans can overlap across queues and do not by themselves describe an application critical
path. No speedup or safe scheduling relaxation follows from these records alone.

The diagnostic captures counts, opcode tags and offsets, not guest command payloads or
shader bytes. Extensions that qualify wait placement or later disqualifiers can be reviewed
separately; this schema makes no claim that a rejected wait is safe to move or remove.
