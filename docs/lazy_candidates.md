# Candidates computed during DFS

Research references:

- [MESM, HPEC 2024](https://arifuzzaman.faculty.unlv.edu/paper/HPEC24_subgraph.pdf),
  section IV-B: intersect the smallest neighbor set first to bound subsequent
  intermediate sets. Its reported whole-system memory reductions are not a claim
  about intersection ordering alone.
- [LIGHT, ICDE 2019](https://shixuansun.github.io/files/ICDE19-LIGHT.pdf), sections
  IV–V: separate COMP from MAT, delay materialization and reuse candidate-set
  computations based on their dependencies.

The directed implementation here applies smallest-first intersections and
on-demand structural candidates with dependency-aware reuse. It does not implement
the complete MESM filtering/parallel pipeline, or LIGHT's full COMP/MAT execution
planner, minimum-set-cover search and SIMD/SMT implementation.

## Modes

`--candidate-mode lazy` is the default. It uses CSR-based DFS and retains directed
successor-equivalence compression, label constraints, weak-degree filtering,
self-loop checks and injectivity. It computes a fixed connected-first order,
prioritizing already-bound neighbors, rare labels and then higher query degree.
Disconnected components are supported. No data-query edge relations or tries are
built. The relation-based containment/failure/failing-set machinery from the old
engine is not used by this mode.

`--candidate-mode eager` keeps the original relation/trie preprocessing and
TriFMatch pruning path, useful for comparison and queries that benefit from
stronger preprocessing. Both modes preserve every ordered, injective, non-induced
mapping. Both support the same labels, directed arcs, limits and JSON output.
Lazy mode now supports the root-partitioned worker pool described in
[parallel DFS](parallel_dfs.md); eager remains sequential.

## Candidate views and correctness

A candidate computation is keyed by the target label and normalized pairs
`(mapped predecessor ID, required arc directions)`. Structural operands are
outgoing and/or incoming CSR slices, together with the label index when needed.
They are sorted by current cardinality with `--intersection-order size` (default).
`--intersection-order query` keeps the predecessor order for comparison.
Intersections stop immediately on an empty result. A uniform-label operand is
omitted when it would just intersect with all data vertices.

Candidates are created only when DFS reaches a vertex. A single CSR operand is
borrowed without copying. Otherwise each depth owns at most one cached result,
and one scratch buffer is shared by the traversal. No history of all prefixes is
retained. Identical dependency keys can reuse the current depth's cached result
or borrow a live ancestor's candidate view. An ancestor-owned view is never saved
as a persistent cache entry; it cannot survive its owner's DFS lifetime.

Injectivity and vertex-specific self-loop/degree conditions are checked while
iterating each candidate. Used-vertex exclusions are deliberately not cached:
vertices with identical structural dependencies can have different used sets.
Both outgoing and incoming arc directions belong to the key. A changed binding
invalidates reuse even if the query vertex and label are unchanged.

With explicit `--incoming-mode memory`, an incoming CSR index is built only if
the selected order needs incoming neighbors. The CLI now defaults to `scan`,
using weak neighbors with per-candidate direction checks, without this index. It is global to the data graph, not replicated per query edge. In lazy
mode the `.tcsr` label-pair edge index is consumed in bounded chunks for validation
and CRC, but is not retained in RAM. The binary format and existing caches remain
compatible; conversion still writes complete caches usable by either mode.

## Metrics and interpretation

- `peak_rss_bytes`: Linux `getrusage(RUSAGE_SELF).ru_maxrss`, including graph loading,
  incoming-index construction, query work and result buffering for that process.
- `peak_candidate_buffer_bytes`: allocated capacities of the owned candidate
  vectors and scratch vector, excluding CSR storage and small dependency metadata.
- `candidate_computations`, `candidate_cache_hits`, `candidate_shared_hits`,
  `candidate_intersections`: counters for the lazy provider. These are `null` in
  eager mode, where equivalent counters are not instrumented.

With multiple workers, candidate-buffer bytes sum the worker high-water capacities.
The output still enumerates every mapping and streams rows. Different DFS orders
can emit different prefixes when explicitly stopping at a count limit; unlimited
complete results must agree as sets. Therefore a limited run's execution times
cannot predict a full run's speedup.

Tests cover lazy/eager/brute-force equality, directed reciprocal constraints,
self-loops, disconnected queries, labels, source IDs, changed dependencies,
ancestor-view lifetimes, no-copy CSR views, and cardinality-ordered intersections.

Finite workspace providers can return a sorted superset with `exact=false`;
DFS and lookahead must call `accepts` before using a value. Ancestor sharing is
disabled in this path to keep donated candidate ranges deterministic. See
[low-memory execution](low_memory.md).
