# QSwift — Four Modes, One Decoder

MIT-licensed core compression package from Qytte: **QLz, Flash, Turbo (default), Maximus**. Each file restores through the same `-d` command. All outputs are lossless; format is detected from bytes, not extension.

**Qstream Smart Builder is separately licensed and is not included in this repository.** Its proprietary trainer, profile-aware encoder and implementation must never be uploaded here. The included Qstream benchmark JSON contains measured numbers only, not implementation or profiles.

## Build

Linux (Debian/Ubuntu): install `build-essential libzstd-dev`, then run `sh build.sh`.
macOS: install Xcode command-line tools and a compatible Zstandard development package, then run `sh build.sh` (set compiler include/library paths when needed).
Windows: use an MSYS2/MinGW C++17 environment with Zstandard development libraries and run `sh build.sh`. Windows/macOS builds of this source-only release have not been verified in this release session.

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

Core format support: QSPL, QSNP, QLZ4, QSWT (including older methods), QVM4, QVMM and ordinary compatible entropy frames. Profile-aware QSM streams require the separate licensed integration. Invalid or unsupported options fail rather than silently enabling another path.

## Benchmarks

Results are measured on specific workloads, not guaranteed winners or universal throughput claims. Original MB/s uses summed best-of-run phase times. Peak RAM means process VmHWM, not codec working memory. Detailed values and codec versions are in the benchmark files. Product rows are highlighted in website graphics; no winner cells are highlighted.


### Frozen native core comparisons

| Dataset | Mode | Reduction | Encode MB/s | Decode MB/s | Encode peak MiB | Decode peak MiB |
|---|---|---:|---:|---:|---:|---:|
| reference | QLz | 56.5% | 617.6 | 1774.4 | 8.4 | 9.2 |
| reference | QSwift Flash | 57.0% | 544.8 | 2102.4 | 10.2 | 9.2 |
| reference | QSwift Turbo | 74.1% | 228.8 | 971.6 | 10.2 | 9.7 |
| reference | QSwift Maximus | 79.0% | 1.3 | 553.8 | 86.9 | 14.6 |
| silesia | QLz | 52.7% | 451.0 | 1109.5 | 108.7 | 125.6 |
| silesia | QSwift Flash | 52.5% | 442.9 | 1954.6 | 165.9 | 127.7 |
| silesia | QSwift Turbo | 68.8% | 268.3 | 1044.9 | 103.8 | 120.0 |
| silesia | QSwift Maximus | 75.4% | 2.9 | 337.0 | 641.7 | 224.9 |
| clickbench | QLz | 80.8% | 638.6 | 1153.9 | 207.6 | 213.7 |
| clickbench | QSwift Flash | 81.4% | 568.1 | 1623.5 | 319.4 | 213.3 |
| clickbench | QSwift Turbo | 89.2% | 480.3 | 1235.6 | 196.9 | 221.7 |
| clickbench | QSwift Maximus | 93.0% | 2.8 | 430.8 | 1099.9 | 400.6 |

### Compress data further with Qstream

100 synthetic cloud-event JSON files (469,116 original bytes), trained on 80 separate files. These are the Qstream multi-codec integration measurements, not this source package's profile functionality.

| Engine | Standard reduction | With Qstream (per file) | Extra storage saved (per file) |
|---|---:|---:|---:|
| QSwift Maximus | 71.1% | 89.7% | 64.1% |
| QSwift Turbo | 69.5% | 86.9% | 57.0% |
| Zstandard 19 | 71.0% | 87.9% | 58.4% |
| Zstandard 3 | 69.5% | 85.2% | 51.5% |
| zlib 6 | 70.8% | 85.1% | 49.0% |
| Brotli 5 | 73.0% | 80.9% | 29.2% |
| gzip 6 | 70.6% | 79.7% | 31.2% |

Per-file values include headers, not shared profiles. Count 6,620 B once; QSwift ID-packed results additionally require the 6,220 B companion profile. Full net accounting: https://qytte.com/benchmarks . These profiles remain fixed and do not grow with the file count. Every measured file restored exactly. AI-data results are not yet measured.

## Run your own test

Use your own input files, encode each with the desired mode and decode with `-d`. Compare the restored files byte-for-byte. For timing use your operating system's tools or a repeat-run harness; record hardware, versions, data hashes and whether timing includes I/O. Never substitute wall-clock file-command time for codec-only timing in comparisons.

## Publish this as a new GitHub repository

1. Create an empty repository, for example `qswift`, under your GitHub account.
2. Unzip this package. Upload **only the contents of `qswift-core/`**, including LICENSE and third-party notices. Do not upload the parent Qytte project, qswift/private, owner documents, SDKs, keys or trained customer profiles.
3. Use the repository description: `Four-mode MIT lossless compression: QLz, Flash, Turbo and Maximus with one unified decoder. Optional licensed Qstream Smart Builder.`
4. Keep these benchmark files and methodology notes when displaying results. Add future benchmark runs as new files; do not overwrite frozen baselines.
5. Build and run `python3 test.py` on each supported target before publishing that target's executable.

## Licensing

Qytte core code: MIT (LICENSE). Third-party code retains its own notices. Qstream Smart Builder: proprietary commercial licence; Qstream for QSwift is 50% of the equivalent Qompress tier. Prices and trial terms are confirmed individually.

Trial SDK request: https://qytte.com/licensing . Documentation: https://qytte.com/guide .
