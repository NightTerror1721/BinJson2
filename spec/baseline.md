# Legacy BinJson baseline (BinJson 2, phase F0)

Measured with `BinJsonBaselineBenchmark` (EditMode, Explicit) in the Unity editor (Mono), 2026-10-31 12:24 UTC, Unity 2023.1.22f1.
Times: median of 5 passes after one warm-up, whole dataset per pass. Allocated: bytes allocated by one pass (all threads, ProfilerRecorder "GC Allocated In Frame"; -1 if a frame boundary fell inside the pass).

| | Official levels (level.bjson in Resources/*.bytes) | Save (user/save.rqsav, read-only copy) | Achievements (bin/achvx.dat, read-only copy) |
|---|---:|---:|---:|
| Documents | 1,220 | 1 | 1 |
| Read failures | 0 | 0 | 0 |
| Total bytes | 13,933,773 | 313,430 | 7,969 |
| Largest document (bytes) | 80,712 | 313,430 | 7,969 |
| Deflate (Optimal) total bytes | 963,610 | 17,512 | 775 |
| Values (nodes) | 1,001,969 | 17,931 | 535 |
| Most values in one document | 5,932 | 17,931 | 535 |
| Max depth | 8 | 24 | 4 |
| Largest array/object | 672 | 105 | 89 |
| Longest string (bytes) | 44 | 18 | 38 |
| Longest key (bytes) | 20 | 40 | 9 |
| Largest binary (bytes) | 0 | 0 | 0 |
| Distinct keys | 112 | 112 | 5 |
| Key occurrences | 932,070 | 16,860 | 445 |
| Key bytes (with prefixes) | 8,163,686 (58.6 %) | 230,672 (73.6 %) | 3,939 (49.4 %) |
| String value bytes | 819,306 | 14,375 | 1,535 |
| Read, median ms | 309.0 | 4.6 | 0.2 |
| Read, best ms | 303.8 | 4.3 | 0.2 |
| Read, allocated bytes | 205,622,325 | 3,418,018 | 118,375 |
| Write (WriteAsBytes), median ms | 216.7 | 4.3 | 0.1 |
| Write, allocated bytes | 93,418,792 | 2,150,069 | 45,543 |
| ReadAsync, one pass ms | 1611.7 | 26.0 | 0.8 |
| ReadAsync, allocated bytes | 442,028,015 | 7,634,651 | 251,113 |
