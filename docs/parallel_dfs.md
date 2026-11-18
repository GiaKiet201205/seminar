# Root-partitioned parallel DFS

The default CLI candidate mode is `lazy`, with one worker. Explicit `--threads auto`
selects hardware concurrency. The C++ API defaults to one worker
unless `worker_threads` is set. Eager relation/trie execution remains sequential;
explicitly requesting more than one thread with eager is rejected.

## Profile for 8 GB RAM and four cores

For Linux machines with 8 GB RAM and four cores/four threads, run through
`python3 run.py --profile 8gb-4core DATA --query QUERY --all`. This profile
uses lazy CSR, defaults to four workers, and restricts inherited CPU affinity to
at most four distinct physical cores allowed by the caller. It rejects eager
mode, more than four workers and `--no-binary-cache`. Explicit `--threads 1`
through `4` remain available; `auto` selects four. Summary output remains the
default; explicit matches output streams to disk as usual.

The wrapper now defaults to one compiler job; `--build-jobs` can change it. After building, the wrapper sets a 6 GiB
per-process virtual-address-space soft limit inherited by conversion and matching
(or preserves a stricter existing limit). This leaves nominal headroom on an
8 GB machine but is not an aggregate system RAM limit or a guarantee for every
dataset/query. Oversized allocations fail; no results or search branches are
silently discarded. CPU affinity on a larger machine does not reproduce a slower
CPU. See [cycle3 validation](cycle3_validation.md) for the measured Pokec run.

## Tasks and dynamic balancing

- Initial tasks contain small ranges of root candidates (up to 32 per claim).
  Root candidates refer to the first query vertex in the fixed search plan, which
  need not be query vertex ID 0. Millions of roots are not enqueued at once.
- A bounded global multi-producer/multi-consumer queue holds donated DFS work.
  Workers take a task, process it, and return for another. Queue capacity is
  `max(8, 8 * workers)` tasks.
- At any DFS depth, a large unvisited candidate interval can be split in half.
  The donor retains one half and publishes the other with a copy of its fixed
  mapped prefix. `--split-threshold` controls this (default 256, minimum 2).
- Candidate arrays are not copied into tasks: the recipient recomputes the same
  sorted structural candidates for the fixed prefix and uses the disjoint range.
  Injectivity and self-loop/degree checks are applied normally.
- Termination requires no remaining roots, no queued tasks, and no in-flight
  producers. An empty queue alone does not mean the search is finished.

The default is a central task queue with work donation. Explicit `--scheduler steal`
uses per-worker deques under a shared mutex, with local LIFO and remote FIFO
claims. A single root with a large subtree can use several workers in either mode.

## Ownership and correctness

CSR data, labels, original IDs, the query and the selected order are shared.
Explicit incoming-mode memory prepares incoming CSR before worker launch; the
default incoming-mode scan uses shared weak topology and validates arc directions. Each worker owns its candidate
cache, scratch buffer, embedding, used-vertex bitmap, successor-equivalence state
and output buffer. Intersection diagnostic counters are thread-local.

Successor-equivalence canonicalization still applies globally: even when an
expanded mapping has a root belonging to another task, that noncanonical search
branch is pruned there. Splitting preserves this invariant because a fixed prefix
is donated only after the donor validated it. Tests compare full mapping sets,
including a bidirectional square whose equivalent roles cross root partitions.

## Buffered result output

`--result-buffer-rows` defaults to 256 rows per worker. Each worker buffers dense
query-vertex-ordered rows, converts original IDs and formats a JSON chunk outside
the file lock. Only appending the whole chunk, its separator and its row count
requires the write mutex. One final `.json` is produced through the existing
atomic `.json.part` publication mechanism. This avoids per-worker temporary files
and an extra merge pass over potentially large output.

The batch C++ callback (`on_match_batch`) may be invoked concurrently, with a
borrowed pointer valid only for the duration of the callback. The built-in writer
is thread-safe. The legacy `on_match` callback remains serialized in batches.

A global atomic reservation grants result slots per batch. Explicit finite count
limits cannot be exceeded by competing workers. Timeout stops new DFS work and
then drains rows already found; flushing and joining can extend past the deadline.
Default time and result limits remain disabled. An output exception or worker
failure cancels the queue, joins workers, and propagates the error; a failed run
never publishes a completed JSON result.

Result order is nondeterministic. Full unlimited runs must agree as sets with a
one-worker run; limited runs can return different valid subsets.

## Diagnostics

The JSON header records requested/configured threads, split threshold and buffer
size. Summary fields include actual worker slots, active workers, tasks created,
processed, fully completed and split, peak queued tasks, and output batches.
An empty query uses one worker; an impossible query or a zero budget can finish
without creating workers. Lazy candidate-buffer bytes are the sum of worker
high-water capacities, not the size of the shared graph. RSS remains the whole
process high-water measurement.

Tests cover 1/2/4/8 workers, a single eligible hub root, donated prefixes, root-
spanning equivalence, output batches of 1/7/64/4096 rows, exact count limits,
timeout/draining, sparse original IDs, disconnected queries, self-loops and writer
exceptions. ThreadSanitizer tests cover worker callbacks and concurrent JSON output.
