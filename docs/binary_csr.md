# TriFMatch binary CSR, version 1

Files use `.tcsr`, magic `TRIFCSR1`, and little-endian fixed-width words. Native
C++ structure padding is never written in the header. The format preserves directed
arcs, labels, original 64-bit vertex IDs, weak adjacency used for planning, and
prepared label/edge indexes. It is specific to TriFMatch.

| Field | Type / length |
|---|---|
| Magic | 8 bytes: `TRIFCSR1` |
| Version | uint32: 1 |
| Flags | uint32: bit 0 directed (required), bit 1 original IDs present |
| N: vertices | uint64 |
| M: directed arcs | uint64 |
| W: weak adjacency entries | uint64 |
| L: label slots | uint64 |
| K: label-pair index groups | uint64 |
| Vertex labels | N × uint32 |
| Original vertex IDs, if flag bit 1 set | N × uint64 |
| Outgoing CSR offsets | (N+1) × uint32 |
| Outgoing destinations | M × uint32 |
| Weak CSR offsets | (N+1) × uint32 |
| Weak neighbors | W × uint32 |
| Label-index offsets | (L+1) × uint32 |
| Vertices grouped by label | N × uint32 |
| Label-pair indexes | K records described below |
| CRC32 | uint32, over all preceding bytes |

Each label-pair record contains a uint64 key `(source_label << 32) | destination_label`,
a uint64 edge count C, followed by C pairs of uint32 vertex IDs. These pairs use
weak adjacency and preserve their lexicographic order; direction constraints are
applied during query preprocessing. The total of all C values is W.

The header occupies 56 bytes. Version 1 supports counts and offsets below 2^32−1,
matching the current engine. Original IDs can be arbitrary uint64 values. Internal
vertex IDs are dense and stable across text and binary loading. Without an original-ID
array, original IDs equal internal IDs.

The loader checks header/version/flags, exact file size, CRC, offset boundaries,
endpoint ranges and label-index ranges. A damaged file is rejected before matching.
The writer publishes a completed file atomically, refusing to overwrite an existing
file. `scripts/convert_graph.py` manages a `.source.json` sidecar with source path,
size, mtime in nanoseconds and format version, so `run.py` can reuse fresh caches
and regenerate stale derived files. Use `--force` with the conversion script to
replace a damaged cache. A `.tcsr` can be used independently of the original text.

Legacy three-file degree/adjacency/label I/O remains available in the Graph API.
The single-file format additionally preserves original IDs and prepared indexes,
which avoids reparsing, sorting, ID remapping and index construction on each run.

`--candidate-mode lazy` validates and checksums the label-pair index in bounded
chunks without keeping it in memory; `eager` loads it normally. This loading policy
does not change the format or require regenerating caches. Incoming CSR is derived
only when the lazy query order needs it.
