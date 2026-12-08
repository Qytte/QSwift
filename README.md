# QSwift - Four Modes, One Decoder

MIT-licensed core compression package from Qytte: **QLz, Flash, Turbo (default), Maximus**. Each file restores through the same `-d` command. All outputs are lossless; format is detected from bytes, not extension.

**Free for personal and commercial use under MIT.** QStream Smart Builder is the separately licensed upgrade for reusable trained profiles. The included QStream JSON provides measured comparison results.

## Four modes for four priorities

| Mode | Purpose | Measured benefit on the reference set |
| --- | --- | --- |
| QLz | Fast encoding for caches, queues and temporary storage | 617.6 MiB/s encode; 7.68% smaller output than Snappy |
| Flash | Read-heavy assets and hot storage | 2,102.4 MiB/s restore; 1.96× Snappy restore throughput |
| Turbo (default) | Everyday files, APIs, logs and backups | 74.09% reduction; 12.81% smaller output than Zstandard 3 |
| Maximus | Dense archives, distribution and cold storage | 79.01% reduction; 11.65% smaller output than Zstandard 19 |

### Benefits

- **One package, four modes, one restore command:** change your compression priority without changing how files are restored.
- **Lossless and independently restorable files:** preserve every input byte, with format detection from the stream signature.
- **Offline operation:** build locally and compress your own files on your own hardware.
- **Reusable C/C++ sources:** integrate the included headers or use the ready-to-build command-line program.
- **Fast access or dense storage:** Flash focuses on restore throughput, Turbo on everyday balance and Maximus on compact archives.
- **MIT licensing:** use, modify and integrate the core in personal or commercial applications with the included notices.

## Build

Linux (Debian/Ubuntu): install `build-essential libzstd-dev`, then run `sh build.sh`.
macOS: install Xcode command-line tools and a compatible Zstandard development package, then run `sh build.sh` (set compiler include/library paths when needed).
Windows: use an MSYS2/MinGW C++17 environment with Zstandard development libraries and run `sh build.sh`. Target verification: build and run `python3 test.py` in your chosen environment.

C++17, a C compiler, threading and the Zstandard development library are required. LZ4 and csnappy sources are bundled with notices. Tested against Zstandard 1.5.7. Alternatively set `ZSTD_DIR` to a directory containing its single-file `zstd.c`, `zstd.h`, and `zstd_errors.h`.

```sh
sh build.sh
./qswift -e input.json -o input.qsw --mode turbo
./qswift -d input.qsw -o restored.json
python3 test.py
```

Replace `turbo` with `qlz`, `flash` or `maximus`. Turbo is the default. `--passes` adjusts Maximus search; `-T` selects threads. `-C CHUNK_MB` is opt-in Maximus chunking, not a change to default single-frame output.

## What is included

- `qswift.cpp`: four-mode CLI and unified core decoder.
- Three QSwift headers, LZ4 and csnappy sources, build script, exact-restore tests.
- `benchmarks/core-results.json`: aggregate native comparisons for the 30-file corpus, Silesia and ClickBench hits sample.
- `benchmarks/raw-core-results.json`: frozen per-file values, hashes, levels and host/library metadata.
- `benchmarks/qstream-results.json`: separately measured licensed Smart Builder comparisons; no Smart Builder source.

Core format support: QSPL, QSNP, QLZ4, QSWT (including older methods), QVM4, QVMM and ordinary compatible entropy frames. Profile-aware QSM streams require the separate licensed integration. Explicit option validation keeps the selected mode unambiguous.

## Tested data

| Dataset | Files | Original bytes | Contents |
| --- | --- | --- | --- |
| 30-file reference set | 30 | 4,931,340 | Everyday code, web assets, JSON, CSV, logs and binaries |
| Silesia corpus | 12 | 211,938,580 | Standard text, XML, database, medical-image and program corpus |
| ClickBench hits (100 MB) | 1 | 100,000,071 | 118,947 tab-separated web-analytics rows |

**43 input files, 316,869,991 original bytes and 516 file/compressor results** across the complete native comparison. All frozen comparison rows are verified.

## Measured native QSwift results

Throughput below is **MiB of original input per second** (1 MiB = 1,048,576 bytes). Size uses bytes and decimal MB. Native best-of-run phase times are summed; RAM is peak whole-process Linux VmHWM, including program and file buffers. Maximus uses the default parallel search with single-frame output. Full hashes, settings, host information and measurements are in `benchmarks/raw-core-results.json`; aggregate rows are in `benchmarks/core-results.json`.

### 30-file reference set

| Mode | Output bytes | Reduction | Encode MiB/s | Restore MiB/s | Encode peak MiB | Restore peak MiB |
| --- | --- | --- | --- | --- | --- | --- |
| QLz | 2,143,717 | 56.53% | 617.6 | 1774.4 | 8.4 | 9.2 |
| QSwift Flash | 2,120,782 | 56.99% | 544.8 | 2102.4 | 10.2 | 9.2 |
| QSwift Turbo | 1,277,786 | 74.09% | 228.8 | 971.6 | 10.2 | 9.7 |
| QSwift Maximus | 1,035,233 | 79.01% | 1.3 | 553.8 | 86.9 | 14.6 |

### Silesia corpus

| Mode | Output bytes | Reduction | Encode MiB/s | Restore MiB/s | Encode peak MiB | Restore peak MiB |
| --- | --- | --- | --- | --- | --- | --- |
| QLz | 100,234,185 | 52.71% | 451.0 | 1109.5 | 108.7 | 125.6 |
| QSwift Flash | 100,742,846 | 52.47% | 442.9 | 1954.6 | 165.9 | 127.7 |
| QSwift Turbo | 66,075,611 | 68.82% | 268.3 | 1044.9 | 103.8 | 120.0 |
| QSwift Maximus | 52,141,823 | 75.40% | 2.9 | 337.0 | 641.7 | 224.9 |

### ClickBench hits (100 MB)

| Mode | Output bytes | Reduction | Encode MiB/s | Restore MiB/s | Encode peak MiB | Restore peak MiB |
| --- | --- | --- | --- | --- | --- | --- |
| QLz | 19,168,056 | 80.83% | 638.6 | 1153.9 | 207.6 | 213.7 |
| QSwift Flash | 18,645,762 | 81.35% | 568.1 | 1623.5 | 319.4 | 213.3 |
| QSwift Turbo | 10,816,630 | 89.18% | 480.3 | 1235.6 | 196.9 | 221.7 |
| QSwift Maximus | 6,980,662 | 93.02% | 2.8 | 430.8 | 1099.9 | 400.6 |

### Positive size comparisons

| Comparison - smaller complete output | Reference | Silesia | ClickBench |
| --- | --- | --- | --- |
| QSwift Maximus vs Zstandard 19 | 11.65% | 1.42% | 0.79% |
| QSwift Turbo vs Zstandard 3 | 12.81% | 0.09% | 0.00% |
| QSwift Turbo vs gzip 6 | 13.58% | 3.14% | 15.33% |
| QSwift Flash vs Snappy | 8.67% | 0.60% | 18.06% |
| QLz vs Snappy | 7.68% | 1.10% | 15.77% |

On the reference set Maximus is also **3.45% smaller than Brotli 11**, and Flash is **3.66% smaller than LZ4**. Maximus stores the 100 MB ClickBench sample in **6.98 MB**, a **93.02% reduction**. These comparisons use summed complete output bytes, not averaged per-file percentages. Displayed percentages are rounded; raw bytes retain their full precision.

All 516 frozen file/compressor results, including standard-compressor rows, remain available in the included raw JSON. [Explore the full published benchmark tables](https://qytte.com/benchmarks).

## Run your own test

Use your own input files, encode each with the desired mode and decode with `-d`. Compare the restored files byte-for-byte. For timing use your operating system's tools or a repeat-run harness; record hardware, versions, data hashes and whether timing includes I/O. Label file-command wall-clock timing separately from codec-only timing.

## Licensing

Qytte core code: MIT (LICENSE). Third-party code retains its own notices. QStream Smart Builder: proprietary commercial licence; QStream for QSwift is 50% of the equivalent Qompress tier. Prices and trial terms are confirmed individually.

Trial SDK request: https://qytte.com/licensing . Documentation: https://qytte.com/guide .

## Make your data smaller. Store more. Go further with QStream.

Keep the free QSwift package for everyday compression, then add **licensed QStream Smart Builder** for repeated data types. QStream learns reusable structure from representative files and keeps it in a fixed shared profile. Each later file restores independently with the matching profile. Smaller outputs mean less storage and fewer bytes to transfer for these measured workloads.

**Measured cloud-event study:** 100 generated JSON test files, **469,116 original bytes**, with profiles trained on **80 separate files**. Every tested result restored byte-for-byte.

| Engine | Standard reduction | QStream per-file reduction | Smaller per-file output | Shared profile bytes | Net batch bytes | Net batch reduction |
| --- | --- | --- | --- | --- | --- | --- |
| QSwift Maximus | 71.15% | 89.65% | 64.12% | 12,840 | 61,409 | 86.91% |
| QSwift Turbo | 69.50% | 86.88% | 56.97% | 12,840 | 74,405 | 84.14% |
| QSwift Flash | 56.31% | 72.68% | 37.47% | 12,840 | 141,012 | 69.94% |

Per-file results include complete stream headers. Net batch figures add each required profile once: the 6,620-byte profile, plus the 6,220-byte companion profile where QSwift ID packing is used. The shared profiles remain fixed as the file count grows. Reductions are measured from original bytes; “smaller output” compares against the same engine without QStream. These are the cloud-event measurements, distinct from the native dictionary study.

**[Make your data smaller with QStream →](https://qytte.com/qstream)**  
**[Request a QSwift + QStream or Qompress + QStream evaluation →](https://qytte.com/licensing)**

QStream is a separate commercial product. Its evaluation provides the trainer, profiles and integration; this free MIT download provides the open-source core.

Documentation: https://qytte.com/guide · Qytte: https://qytte.com
